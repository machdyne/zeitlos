#
# Zeitlos release tooling -- the build half.
#
# Deliberately drives the TOP-LEVEL MAKEFILE rather than reimplementing
# what it does. A release built by a second, parallel set of build rules
# is a release that can differ from what `make BOARD=x flash` produces
# on a developer's machine, and that difference would only ever be
# discovered from a bug report. So everything here is a `make` call with
# variables set; nothing here knows how to run yosys.
#
# Order per target, and the reasons for it:
#
#   1. Full software clean, ONCE for the whole release. sw/ has no
#      per-board object directories -- every app builds its .o files
#      next to its source -- so a clean is how a release guarantees it
#      is not linking something left over from a developer's last
#      build.
#
#      It used to happen per target, because sw/apps/net was built per
#      board: NET_PHY chose one driver, and switching it changed no
#      .c file, so nothing in a dependency graph noticed and the link
#      reused an eth.o compiled for the other one. net now links both
#      drivers and chooses at runtime (sw/apps/net/net_phy.h), so
#      nothing under sw/ varies by board and the kernel, the apps and
#      the core app archive are built exactly once.
#
#   2. Wipe output/<board>. lakritz_uart and lakritz_langkatze share
#      output/lakritz, because the Makefile keys that directory off
#      BOARD and not off the target. If the second build fails at
#      place-and-route, the first build's soc.bit is still sitting
#      there looking perfectly valid, and it would be picked up and
#      shipped under the wrong name. Removing it makes that failure
#      loud.
#
#   3. Gateware (which pulls in the BIOS -- the Makefile's `zeitlos`
#      target does bios, soc, os and apps in one chain, and the BIOS
#      has to be built before `soc` because ecpbram splices bios.hex
#      into the bitstream's BRAM).
#
#   4. Per target: the gateware, then the flash image assembled from
#      that plus the shared kernel and archive.
#
# Between 3 and 5 the pnr log is read for timing. See check_timing().
#

import json
import os
import re
import shutil
import subprocess
import sys

import gen
import layout as layout_mod
import mkflashimg
import spec


class BuildError(Exception):
    pass


def run(cmd, cwd, env=None, dry=False, echo=True):
    if echo:
        print("    $ %s" % " ".join(cmd))
    if dry:
        return ""
    e = dict(os.environ)
    if env:
        e.update(env)
    r = subprocess.run(cmd, cwd=cwd, env=e, text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        # Show the tail rather than the whole thing -- a failed yosys or
        # nextpnr run is thousands of lines and the useful part is at
        # the bottom.
        tail = "\n".join(r.stdout.splitlines()[-40:])
        raise BuildError("command failed: %s\n\n...\n%s"
                         % (" ".join(cmd), tail))
    return r.stdout


# ---------------------------------------------------------------------
# Version
#
# sw/common/zversion.h's comment says the version is hand-maintained
# and deliberately carries no build date or git hash, so that "is the
# flashed image the one I just built?" stays answerable by comparing
# bytes. That is a good reason and this tool does not override it.
#
# So the version is VERIFIED, not generated. `zrelease build v0.0.3`
# against a header still saying 0.0.2 stops before it builds anything,
# rather than shipping an image whose `info` app reports the previous
# release. `--bump` edits the header, as a deliberate act you then
# commit.
# ---------------------------------------------------------------------

VERSION_H = "sw/common/zversion.h"


def read_version(root):
    path = os.path.join(root, VERSION_H)
    if not os.path.exists(path):
        raise BuildError("%s: not found" % VERSION_H)
    with open(path) as f:
        m = re.search(r'#define\s+Z_OS_VERSION\s+"([^"]*)"', f.read())
    if not m:
        raise BuildError("%s: no Z_OS_VERSION" % VERSION_H)
    return m.group(1)


def bump_version(root, version):
    path = os.path.join(root, VERSION_H)
    with open(path) as f:
        text = f.read()
    new = re.sub(r'(#define\s+Z_OS_VERSION\s+")[^"]*(")',
                 r"\g<1>%s\g<2>" % version, text)
    with open(path, "w") as f:
        f.write(new)


def normalise_version(v):
    """v0.0.3 and 0.0.3 are the same release; the tag keeps the v."""
    return v[1:] if v.startswith("v") else v


def git_commit(root):
    """(commit, [dirty paths]).

    `git status --porcelain` already omits anything .gitignore covers,
    which is where build output, release artifacts and Python bytecode
    live -- so what comes back is genuinely tracked-or-new source. The
    paths are returned rather than just a boolean because "the tree is
    dirty" without saying which file is an instruction to go run a
    second command, and the answer is usually one file you forgot.
    """
    try:
        out = subprocess.run(["git", "rev-parse", "HEAD"], cwd=root,
                             capture_output=True, text=True)
        commit = out.stdout.strip() or "unknown"
        status = subprocess.run(["git", "status", "--porcelain"], cwd=root,
                                capture_output=True, text=True).stdout
        paths = [l[3:].strip() for l in status.splitlines() if l.strip()]
        return commit, paths
    except OSError:
        return "unknown", []


# ---------------------------------------------------------------------
# Timing
#
# The top-level Makefile already greps pnr.log for "FAIL at" and prints
# a warning, and its comment explains why: a bitstream that missed
# timing still programs and still half-works, which is far harder to
# debug than one that refused to build.
#
# A warning is the right response during development. For a release it
# is not -- nobody reads scrollback from a build they did not run, and
# an intermittently-misbehaving image is the single worst thing to put
# behind a download link. So this fails the build, with --allow-timing-fail
# as the deliberate override.
# ---------------------------------------------------------------------

# nextpnr reports Fmax MORE THAN ONCE per run -- once after placement,
# from an estimate, and again after routing with real delays. Reading
# the whole log and keeping every match concatenates the rounds, which
# shows each clock twice with different numbers and, worse, fails a
# release on a placement estimate that routing then fixed.
#
# The final report is the only one that describes the bitstream that
# was actually written, so it is the only one that counts.
#
# Split on repetition rather than on a header string: a clock name
# appearing for the second time means a new round has started. That
# needs no assumption about nextpnr's wording, and copes with one
# round, two, or some future number.
_FMAX = re.compile(r"Max frequency for clock\s+'([^']+)':\s+"
                   r"([\d.]+)\s*MHz\s+\(([A-Z]+) at ([\d.]+)\s*MHz\)")

# Domains that are not a clock anybody wrote. nextpnr names a domain
# after whatever drives it, and paths that begin or end at an IO pin
# get bucketed under the IO primitive's own name rather than a net from
# the design. Those are reported and recorded, but they do not by
# themselves block a release: there is no PLL to retune and no
# constraint in the .lpf that asked for them, so a "FAIL" here is
# usually nextpnr assuming a default target for a path that has no
# meaningful frequency at all.
#
# NOT ignored silently. They are shown in the summary, kept in
# MANIFEST.json, and named in the build output, so a real problem
# hiding behind one is visible rather than swallowed. Set
# strict_io_timing=True to gate on them too.
# A domain is a REAL clock if a net name precedes the primitive
# suffix: "$glbnet$CLK_48$TRELLIS_IO_IN" is CLK_48 -- the system clock,
# arriving on a pin rather than from a PLL -- and missing 48MHz there
# is a hard failure. Only a bare "TRELLIS_IO_IN", with no net name at
# all, is nextpnr bucketing stray IO paths under the primitive.
#
# Taking the last $-segment and matching on that treated the two as
# the same thing, which would have let a genuine system-clock failure
# through as an advisory. The whole point of the advisory category is
# that it covers domains nobody asked for; a named clock was asked
# for.
_PSEUDO_SUFFIX = re.compile(r"^(TRELLIS_IO_IN|TRELLIS_IO_OUT|IO_IN|IO_OUT)$",
                            re.I)


def _final_round(entries):
    """The last complete report, split where a clock name repeats."""
    rounds = [[]]
    for e in entries:
        if any(x["clock"] == e["clock"] for x in rounds[-1]):
            rounds.append([])
        rounds[-1].append(e)
    return rounds[-1], len(rounds)


def is_pseudo_domain(name):
    parts = [p for p in name.split("$") if p and p != "glbnet"]
    if not parts:
        return False
    # More than one part means a real net name is in there.
    return len(parts) == 1 and bool(_PSEUDO_SUFFIX.match(parts[0]))


def check_timing(pnr_log, strict_io_timing=False):
    if not os.path.exists(pnr_log):
        return {"clocks": [], "failed": False, "utilisation": {},
                "rounds": 0, "advisory": []}

    with open(pnr_log, errors="replace") as f:
        text = f.read()

    seen = [{"clock": m.group(1), "achieved_mhz": float(m.group(2)),
             "result": m.group(3), "target_mhz": float(m.group(4))}
            for m in _FMAX.finditer(text)]
    clocks, rounds = _final_round(seen)

    # Utilisation is printed once per run today, but take the last
    # occurrence for the same reason as above.
    util = {}
    for m in re.finditer(r"^\s*Info:\s+(\w+):\s+(\d+)/\s*(\d+)\s+(\d+)%",
                         text, re.M):
        util[m.group(1)] = {"used": int(m.group(2)), "total": int(m.group(3)),
                            "percent": int(m.group(4))}

    hard, advisory = [], []
    for c in clocks:
        if c["result"] != "FAIL":
            continue
        if is_pseudo_domain(c["clock"]) and not strict_io_timing:
            advisory.append(c)
        else:
            hard.append(c)

    return {"clocks": clocks,
            "rounds": rounds,
            "failed": bool(hard),
            "failing": hard,
            "advisory": advisory,
            "utilisation": util}


def timing_summary(t):
    if t.get("not_routed"):
        return "not routed after %d minutes" % t["not_routed"]
    if not t["clocks"]:
        return "no timing data"
    parts = []
    for c in t["clocks"]:
        name = c["clock"].rsplit("$", 1)[-1]
        tag = c["result"]
        if c["result"] == "FAIL" and c in t.get("advisory", []):
            tag = "FAIL (advisory)"
        parts.append("%s %.1f MHz %s" % (name, c["achieved_mhz"], tag))
    out = "; ".join(parts)
    if t.get("rounds", 1) > 1:
        out += "   [final of %d reports]" % t["rounds"]
    return out


# ---------------------------------------------------------------------
# The build
# ---------------------------------------------------------------------

def board_jumps(root, board):
    """True if the Makefile packs this board's gateware to reload through
    the jumploader past the first 2 MB: JUMP=1 (opt-in, never a default).

    Asked of the Makefile rather than known here, because the Makefile is
    what decides it -- the same variable adds --bootaddr to ecppack and
    -DJUMPLOADER to yosys (docs/zboot.md sec. 5). A second list here
    would be a second thing to keep in step.
    """
    out = subprocess.run(["make", "-s", "-p", "-n", "BOARD=" + board, "nosuchtarget"],
                         cwd=root, capture_output=True, text=True).stdout
    return any(line.strip() == "JUMP = 1" for line in out.splitlines())


def build_software(root, core_apps, dry=False, jobs=None):
    """Kernel, apps and the core app archive. ONCE for the whole release.

    Nothing under sw/ varies by board any more. It used to: sw/apps/net
    was compiled against one NIC driver chosen by NET_PHY, which made
    net.bin -- and therefore the core app archive, and therefore the
    entire software half of a release -- board-specific for the sake of
    one object file. net now links both drivers and picks one at
    runtime from the feature CSR (sw/apps/net/net_phy.h).

    So this runs once, and every target's flash image embeds the same
    kernel.bin. `core_apps` is the Makefile's whole CORE_APPS list; the
    archive of it ships as zeitlos-apps.zar and goes into every image
    whose board omits nothing (target_zar() handles one that does).

    The BIOS is NOT here: it is board-specific (-DBOARD_x, -DFPGA_x)
    and is baked into the bitstream by ecpbram, so it belongs to the
    gateware step.
    """
    arch = spec.derive_arch(root)
    zar = os.path.join(root, "output", "releases", "apps.zar")

    print("\n=== software (shared by every target) ===")
    print("    arch %s   core apps: %s" % (arch, ", ".join(core_apps)))

    mk = ["make", "-C", root, "ARCH=" + arch]
    if jobs:
        mk += ["-j%d" % jobs]

    print("  [1/3] cleaning")
    run(mk + ["clean_os", "clean_apps"], root, dry=dry)

    print("  [2/3] kernel and apps")
    run(mk + ["os"], root, dry=dry)
    run(mk + ["apps"], root, dry=dry)

    print("  [3/3] core app archive, and the files in flash")
    run(mk + ["OUTDIR=output/releases", "core-files"], root, dry=dry)
    zar_cmd = zar_command(root, zar, core_apps)
    out = run(zar_cmd, root, dry=dry)
    for line in (out or "").strip().splitlines():
        print("        %s" % line)

    return {"zar": zar,
            "kernel": os.path.join(root, "sw/os/kernel.bin"),
            "arch": arch,
            "core_apps": list(core_apps)}


# -- the sim image (docs/sim_parity.md, "Images") --
#
# zeitlos-sim.img: a flash image for the emulator (sim/sys), laid out as
# every target's is, with a BIOS where the gateware would be -- so a
# page that runs Zeitlos sends no gateware, which the emulator has no
# use for. The BIOS is the Lakritz one: the emulated board is a Lakritz
# (without the USB host, for now), and nothing in the BIOS differs
# between the SDRAM boards but the board name.
SIM_IMAGE = "zeitlos-sim.img"
SIM_BIOS_BOARD = ("LAKRITZ", "ECP5")


def build_sim_image(root, outdir, software, dry=False):
    """The sim image, from the shared kernel and core app archive."""
    board, family = SIM_BIOS_BOARD
    print("\n=== the sim image ===")
    run(["make", "-C", os.path.join(root, "sw", "bios"), "bios.bin",
         "BOARD=" + board, "FAMILY=" + family], root, dry=dry)
    out = os.path.join(outdir, SIM_IMAGE)
    run([sys.executable, os.path.join(root, "sim", "sys", "mksimimg.py"),
         "--bios", os.path.join(root, "sw", "bios", "bios.bin"),
         "--kernel", software["kernel"], "--zar", software["zar"], "-o", out],
        root, dry=dry)
    return out


def zar_command(root, zar, apps, tier=None):
    """tools/mkzar.py for `apps` and every file in flash (CORE_FILES,
    made by `make core-files` into output/releases/files), with the
    budgets the Makefile sets for `tier` (default normal) -- the same
    command `make flash_apps` runs."""
    b = spec.core_budgets(root, tier)
    cmd = [sys.executable, os.path.join(root, "tools/mkzar.py"),
           "--budgets", b["budgets_text"], "--store", b.get("store", ""),
           "--files-max", str(b["reserve"]), zar]
    cmd += ["%s=sw/apps/%s/%s.bin" % (a, a, a) for a in apps]
    cmd += ["%s=output/releases/files/%s" % (f, f) for f in b["files"]]
    return cmd


def small_core_bins(root, software, dry=False, small=True):
    """The core apps built small (Z_SMALL, for a board whose CORE_TIER is
    small -- docs/flash_apps.md, "Two sizes of machine") or, with
    small=False, built again as every other board has them. The
    objects are made again either way: sw/common/app.mk's CFLAGS_STAMP
    sees the flags change."""
    mk = ["make", "-C", root, "ARCH=" + software["arch"], "core-bins"]
    if small:
        mk.append("CORE_TIER=small")
    run(mk, root, dry=dry)


def target_zar(root, target, software, dry=False):
    """The core app archive for `target`'s image: the shared one, unless
    the board sets CORE_APPS_OMIT, in which case an archive of the
    board's own list, from the same .bin files -- or the board is small
    (CORE_TIER), in which case the core apps are built small for it, the
    archive made with the small budgets, and the apps built back."""
    apps = target.core_app_list()
    if getattr(target, "core_tier", "normal") == "small":
        key = "zar_small:" + " ".join(apps)
        if key not in software:
            zar = os.path.join(root, "output", "releases",
                               "apps-small-%s.zar" % target.name)
            print("    core apps: built small for %s (CORE_TIER small)"
                  % target.board)
            small_core_bins(root, software, dry=dry)
            try:
                run(zar_command(root, zar, apps, "small"), root, dry=dry)
            finally:
                small_core_bins(root, software, dry=dry, small=False)
            software[key] = zar
        return software[key]
    if apps == software["core_apps"]:
        return software["zar"]
    zar = os.path.join(root, "output", "releases", "apps-%s.zar" % target.name)
    print("    core apps: %s (the board omits %s)"
          % (", ".join(apps),
             ", ".join(a for a in software["core_apps"] if a not in apps)))
    run(zar_command(root, zar, apps), root, dry=dry)
    return zar


# -- another seed, on a timing failure --
#
# Which placement seed meets timing is partly luck: the same netlist
# spreads several MHz across seeds (the Makefile's usb_fmax_sweep has
# the numbers). A target that misses on the board's seed is therefore
# placed and routed again from the same netlist -- no resynthesis,
# `make pnr_again` -- with other seeds, up to `attempts` runs in all,
# and the first that passes is the one that ships. The seed is recorded
# in the manifest and in soc.bit.prov.
#
# The retry seeds are the board's seed + 1, + 2, ... (nextpnr's own
# default is 1, so a board with no seed tries 2, 3, ...), or `seeds`
# when given. A pass on a retry is reported, not hidden: a design that
# needs one is close to the edge, and the next RTL change may push it
# over on every seed.
PNR_ATTEMPTS = 3

# -- a seed that does not route --
#
# On a nearly full part a seed can leave nextpnr ripping up the same few
# arcs for ever (December 2026, lakritz_gpio at 93%: 5 arcs left after
# nine minutes, the same 5 twenty minutes later; another nextpnr routed
# that netlist in seven). It never fails, so nothing would try the next
# seed. A run is therefore stopped after this many minutes and counts as
# a miss. A run that does route takes 5 to 15 minutes; 0 is no limit.
PNR_MINUTES = 60

# Utilisation at or above this (percent of the LUTs) is warned about:
# place and route gets slower and timing worse as a part fills, well
# before it runs out.
UTIL_WARN_PERCENT = 95


def board_pnr_seed(root, common):
    """The seed `make` uses for this board, or None for nextpnr's default."""
    out = subprocess.run(["make", "-s", "-C", root] + common +
                         ["--eval", "zrelease-seed: ; @echo $(PNR_SEED)",
                          "zrelease-seed"],
                         text=True, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL).stdout.strip()
    out = out.splitlines()[-1].strip() if out else ""
    return int(out) if out.isdigit() else None


def run_pnr(cmd, root, boutput, minutes, dry=False):
    """run() a make that ends in place and route, limited to `minutes`.
    True if it finished, False if the limit stopped it; any other
    failure is run()'s BuildError."""
    if minutes:
        cmd = cmd + ["PNR_LIMIT=timeout %dm" % minutes]
    # from the last run, or a time limit could pass for a result
    for stale in ("soc.config", "pnr.log"):
        p = os.path.join(boutput, stale)
        if not dry and os.path.exists(p):
            os.unlink(p)
    try:
        run(cmd, root, dry=dry)
        return True
    except BuildError as e:
        # timeout(1)'s own status, as make reports it, and a netlist to
        # try again from
        if minutes and re.search(r"\*\*\* .*Error 124\b", str(e)) and \
                os.path.exists(os.path.join(boutput, "soc.json")):
            return False
        raise


def not_routed(minutes):
    """check_timing()'s result for a run the limit stopped."""
    return {"clocks": [], "rounds": 0, "failed": True, "failing": [],
            "advisory": [], "utilisation": {}, "not_routed": minutes}


def retry_seeds(first, attempts, seeds=None):
    if seeds:
        return [s for s in seeds if s != first][:max(attempts - 1, 0)]
    base = first if first is not None else 1
    return [base + k for k in range(1, attempts)]


# -- gateware built somewhere else (docs/releases.md, "A release from a tag") --
#
# `build --gateware-only` writes a record beside each bitstream: which
# commit and version it is, its hash, and the timing report and seeds the
# manifest needs. `build VERSION --gateware-from DIR` takes the pair in
# place of synthesis and place and route, and refuses one that is not of
# this commit, not the bitstream recorded, or that missed timing: a
# release assembled from parts must be the release one machine would have
# built.

def gateware_names(target_name):
    stem = "zeitlos-%s-gateware" % target_name
    return stem + ".bit", stem + ".json"


def write_gateware_record(outdir, result, version, commit, dirty):
    bit, rec = gateware_names(result["target"])
    with open(os.path.join(outdir, rec), "w") as f:
        json.dump({"target": result["target"], "version": version,
                   "commit": commit, "dirty": bool(dirty),
                   "defines": result["defines"],
                   "sha256": mkflashimg.sha256(os.path.join(outdir, bit)),
                   "timing": result["timing"], "pnr": result["pnr"]},
                  f, indent=1, sort_keys=True)
        f.write("\n")


def load_gateware(gwdir, target, version, commit, allow_timing_fail=False,
                  allow_dirty=False):
    """(bitstream path, record) for `target`, or BuildError."""
    bit, rec = (os.path.join(gwdir, n) for n in gateware_names(target.name))
    for p in (bit, rec):
        if not os.path.isfile(p):
            raise BuildError("%s: no %s in %s" % (target.name,
                                                  os.path.basename(p), gwdir))
    with open(rec) as f:
        try:
            r = json.load(f)
        except ValueError as e:
            raise BuildError("%s: %s" % (rec, e))
    for key, want in (("target", target.name), ("version", version),
                      ("commit", commit), ("defines", dict(target.defines)),
                      ("sha256", mkflashimg.sha256(bit))):
        if r.get(key) != want:
            raise BuildError("%s: the bitstream in %s has %s %s, not %s"
                             % (target.name, gwdir, key, r.get(key), want))
    if r.get("dirty") and not allow_dirty:
        raise BuildError("%s: the bitstream in %s was built from a tree with "
                         "uncommitted changes" % (target.name, gwdir))
    if not r["timing"]["clocks"]:
        raise BuildError("%s: the bitstream in %s has no timing report"
                         % (target.name, gwdir))
    if r["timing"]["failed"] and not allow_timing_fail:
        raise BuildError("%s: the bitstream in %s missed timing: %s"
                         % (target.name, gwdir, timing_summary(r["timing"])))
    return bit, r


def build_image(root, target, version, outdir, software, bitstream, result,
                lay, dry=False, full_image=False):
    """The flash image (and DFU image) of one target, from its bitstream
    and the shared software: build_target()'s last step."""
    board_lc = target.board.lower()

    print("  [4/4] flash image")

    if dry:
        return result

    parts = {
        "gateware": bitstream,
        "kernel": software["kernel"],
        "apps": target_zar(root, target, software),
    }
    # The jumploader (docs/zboot.md sec. 5) is opt-in, JUMP=1, and
    # lives past the first 2 MB -- outside a release image, which is
    # the first 2 MB. Gateware packed to reload from it would boot
    # from this image and then never reboot, so a release refuses
    # to be built that way.
    jump_bit = os.path.join(os.path.dirname(bitstream), "jump.bit")
    if os.path.exists(jump_bit):
        raise BuildError(
            "%s: %s exists, but %s's gateware does not reload through a "
            "jumploader (JUMP is not set): a stale build? Delete it."
            % (target.name, jump_bit, board_lc))
    img, rows = mkflashimg.build(lay, parts, full=full_image)

    # -- Asset names carry the TARGET but not the VERSION -----------
    #
    # "zeitlos-lakritz_uart.img" rather than
    # "zeitlos-v0.0.3-lakritz_uart.img", so that
    #
    #   .../releases/latest/download/zeitlos-lakritz_uart.img
    #
    # is a permanent URL that always resolves to the newest release.
    # The project README can then print a command that stays
    # correct, which a versioned name would make impossible -- and
    # that README already relies on exactly this for
    # zeitlos.img.gz.
    #
    # The version is not lost: it is the release tag, it is in
    # MANIFEST.json, it is in README.txt next to the files, and the
    # info app reports it from the running system. A filename is the
    # one place it is least useful and most costly.
    os.makedirs(outdir, exist_ok=True)
    stem = "zeitlos-%s" % target.name
    img_path = os.path.join(outdir, stem + ".img")
    with open(img_path, "wb") as f:
        f.write(img)
    print()
    print(mkflashimg.describe(rows, len(img), lay["flash_size"]))
    print()

    # The bitstream also ships on its own, for the fourth iteration
    # of a debugging session when rewriting 1.5MB over JTAG to
    # change one thing is the slow part.
    #
    # The core app archive does NOT ship per target any more -- it
    # is byte-identical on every board now that net picks its
    # driver at runtime, so cmd_build writes one zeitlos-apps.zar
    # alongside zeitlos-kernel.bin.
    dst = os.path.join(outdir, stem + "-gateware.bit")
    shutil.copy2(parts["gateware"], dst)
    result["artifacts"]["gateware"] = os.path.basename(dst)

    # The jumploader ships on its own too: it is built for the die,
    # so it is per target like the gateware, and flashing the
    # gateware alone onto a board that has never had one needs it.
    # As a .bin, not a .bit: openFPGALoader writes only what follows
    # a .bit's header, and the header carries the ZJUMP1 line the
    # kernel re-points the jumploader by. The bytes are the .bit's.
    if "jump" in parts:
        dst = os.path.join(outdir, stem + "-jump.bin")
        shutil.copy2(parts["jump"], dst)
        result["artifacts"]["jumploader"] = os.path.basename(dst)
        result["jump_addr"] = next(r.offset for r in lay["regions"] if r.key == "jump")

    # -- DFU variant ------------------------------------------------
    #
    # The same four artifacts with the gateware relocated to the
    # bootloader's user partition, trimmed to start there. This is
    # what `dfu-util -a 0 -D` writes, so it must not be padded at
    # the front and must not be the full 2MB.
    #
    # Emitted alongside the .img rather than instead of it: a board
    # with a DFU bootloader can still be flashed over JTAG, and the
    # .img is what does that.
    if target.dfu_base:
        dimg, drows = mkflashimg.build_dfu(lay, parts, target.dfu_base)
        dfu_path = os.path.join(outdir, stem + "-dfu.bin")
        with open(dfu_path, "wb") as f:
            f.write(dimg)
        print("    DFU image (dfu-util -a 0 -D), user partition at "
              "0x%06x:" % target.dfu_base)
        print("      %-28s %7d bytes (%d KB)"
              % (os.path.basename(dfu_path), len(dimg), len(dimg) // 1024))
        gwrow = next((r for r in drows if r[0].key == "gateware"), None)
        if gwrow:
            print("      gateware %d of %d bytes (%d%% -- the rest of "
                  "the partition is the same regions at the same "
                  "absolute offsets)"
                  % (gwrow[2], gwrow[3], gwrow[2] * 100 // gwrow[3]))
        print()
        result["artifacts"]["dfu_image"] = os.path.basename(dfu_path)
        result["dfu_base"] = target.dfu_base
        result["dfu_image_bytes"] = len(dimg)

    result["artifacts"]["flash_image"] = os.path.basename(img_path)
    result["image_bytes"] = len(img)
    if parts["apps"] != software["zar"]:
        dst = os.path.join(outdir, "zeitlos-%s-apps.zar" % target.name)
        shutil.copy2(parts["apps"], dst)
        result["artifacts"]["apps"] = os.path.basename(dst)
    result["regions"] = [
        {"region": r.key, "offset": r.offset, "used": used,
         "limit": limit, "file": os.path.basename(p.path)}
        for r, p, used, limit in rows
    ]

    return result


def build_target(root, target, version, outdir, software, dry=False,
                 allow_timing_fail=False, keep_generated=False,
                 jobs=None, full_image=False, strict_io_timing=False,
                 pnr_attempts=PNR_ATTEMPTS, pnr_seeds=None,
                 pnr_minutes=PNR_MINUTES,
                 gateware_only=False, gateware_from=None, allow_dirty=False):
    """Gateware and BIOS for one target, then its flash image.

    `software` is what build_software() returned -- the kernel and the
    core app archive, shared by every target in the release.

    gateware_only (zrelease build --gateware-only): stop after the timing
    gate, and copy the bitstream into `outdir` as the release would name
    it; `software` is then None, and nothing else is built.

    gateware_from (zrelease build --gateware-from DIR): no synthesis or
    place and route; the bitstream and its timing come from DIR, where
    --gateware-only put them (load_gateware()).
    """
    lay = layout_mod.load(root)
    arch = software["arch"] if software else spec.derive_arch(root)
    # The dirty list is not used here -- cmd_build has already decided
    # whether to proceed. Only the commit is wanted, for zspec.vh's
    # provenance header.
    commit, _ = git_commit(root)

    board_lc = target.board.lower()

    # NOT output/<board>. A release build wipes this directory before
    # each target -- it has to, because two targets on one board share
    # it and a failed second build would otherwise leave the first
    # one's soc.bit sitting there looking perfectly valid -- and that
    # wipe must not take a developer's working bitstream with it. The
    # top-level Makefile's OUTDIR exists for this.
    outsub = os.path.join("output", "releases", board_lc)
    boutput = os.path.join(root, outsub)

    print("\n=== %s (%s) ===" % (target.name, target.description))
    print("    board %s   arch %s   nic %s"
          % (target.board, arch, target.nic() or "none"))

    result = {
        "target": target.name,
        "description": target.description,
        "board": target.board,
        "family": target.family,
        "arch": arch,
        "nic": target.nic(),
        "core_apps": target.core_app_list(),
        "defines": {k: v for k, v in target.defines.items()},
        "flash_cmd": target.flash_cmd,
        "notes": list(target.notes),
        "artifacts": {},
    }

    # Refuse before spending twenty minutes in nextpnr to be told the
    # same thing less clearly.
    if board_jumps(root, target.board.lower()):
        raise BuildError(
            "%s: %s's gateware would be built with JUMP=1, to reload through "
            "a jumploader past the first 2 MB -- outside the image a release "
            "makes. Build releases without JUMP (the default; docs/zboot.md "
            "sec. 5)." % (target.name, target.board.lower()))

    cov = gen.check_port_coverage(root, target, spec)
    if cov:
        raise BuildError("%s: %s" % (target.name, "\n  ".join(cov)))

    if gateware_from:
        bitstream, rec = load_gateware(gateware_from, target, version, commit,
                                       allow_timing_fail=allow_timing_fail,
                                       allow_dirty=allow_dirty)
        print("  gateware from %s: %s" % (gateware_from,
                                          timing_summary(rec["timing"])))
        result["timing"] = rec["timing"]
        result["pnr"] = rec["pnr"]
        return build_image(root, target, version, outdir, software, bitstream,
                           result, lay, dry=dry, full_image=full_image)

    with gen.Generated(root, keep=keep_generated) as g:
        # -- generated inputs ------------------------------------------
        g.write("rtl/zspec.vh", gen.zspec_vh(target, version, commit))

        lpf_rel, lpf_text = gen.merged_lpf(root, target)
        lpf_name = target.lpf
        if lpf_rel:
            g.write(lpf_rel, lpf_text)
            lpf_name = os.path.basename(lpf_rel)

        mk = ["make", "-C", root]
        common = ["BOARD=" + target.board,
                  "EXTRA_DEFINES=-DZSPEC",
                  "OUTDIR=" + outsub,
                  "ARCH=" + arch]
        if lpf_name:
            common.append("LPF=" + lpf_name)

        # Board-specific overrides -- see make_vars in spec.py. On the
        # command line, so they beat the Makefile's own `?=` defaults.
        common += target.make_vars
        if jobs:
            mk += ["-j%d" % jobs]

        # -- 1. the BIOS is the only board-specific software ----------
        #
        # -DBOARD_x and -DFPGA_x, and it is spliced into the bitstream's
        # BRAM by ecpbram, so it is rebuilt per target while the kernel
        # and apps are not. Cleaned first for the same reason the
        # kernel and apps were: sw/ has no per-board object dirs.
        print("  [1/4] BIOS (the one board-specific binary)")
        run(mk + common + ["clean_bios"], root, dry=dry)

        # -- 2. wipe this board's output dir --------------------------
        print("  [2/4] clearing %s" % outsub)
        if not dry and os.path.isdir(boutput):
            shutil.rmtree(boutput)

        # -- 3. gateware ----------------------------------------------
        print("  [3/4] gateware (yosys + nextpnr -- this is the slow one)")
        # No `jumploader`: releases are built without JUMP (refused
        # above), and a release image has none (docs/zboot.md sec. 5).
        routed = run_pnr(mk + common + ["zeitlos_pico", "bios", "soc"], root,
                         boutput, pnr_minutes, dry=dry)

        pnr_log = os.path.join(boutput, "pnr.log")
        timing = check_timing(pnr_log, strict_io_timing=strict_io_timing) \
            if routed else not_routed(pnr_minutes)
        print("        %s" % timing_summary(timing))

        # -- another seed if that one missed (see PNR_ATTEMPTS) --------
        first = None if dry else board_pnr_seed(root, common)
        tries = [{"seed": first, "summary": timing_summary(timing),
                  "passed": not timing["failed"]}]
        if timing["failed"] and not dry:
            for seed in retry_seeds(first, pnr_attempts, pnr_seeds):
                if os.path.exists(pnr_log):
                    shutil.copyfile(pnr_log, os.path.join(
                        boutput, "pnr.seed%s.log" % (tries[-1]["seed"] or "default")))
                print("        missed -- placing and routing again "
                      "with seed %d (attempt %d of %d)"
                      % (seed, len(tries) + 1, pnr_attempts))
                routed = run_pnr(mk + common + ["PNR_SEED=%d" % seed,
                                                "pnr_again"],
                                 root, boutput, pnr_minutes)
                timing = check_timing(pnr_log,
                                      strict_io_timing=strict_io_timing) \
                    if routed else not_routed(pnr_minutes)
                tries.append({"seed": seed, "summary": timing_summary(timing),
                              "passed": not timing["failed"]})
                print("        %s" % timing_summary(timing))
                if not timing["failed"]:
                    break
            if len(tries) > 1 and routed:
                # pack again: soc.bit is the first seed's until now
                run(mk + common + ["soc"], root)
                if not timing["failed"]:
                    print("        note: met timing on seed %d, attempt %d "
                          "of %d -- this target is close to the edge."
                          % (tries[-1]["seed"], len(tries), pnr_attempts))
        result["timing"] = timing
        result["pnr"] = {"seed": tries[-1]["seed"], "attempts": tries}
        for c in timing.get("advisory", []):
            print("        note: %s missed its target (%.1f of %.1f MHz). "
                  "That domain is an IO"
                  % (c["clock"].rsplit("$", 1)[-1], c["achieved_mhz"],
                     c["target_mhz"]))
            print("        primitive rather than a clock from the design, "
                  "so it is recorded but not gated.")
            print("        Use --strict-io-timing to treat it as a "
                  "failure.")

        if timing["utilisation"]:
            u = timing["utilisation"]
            key = "TRELLIS_COMB" if "TRELLIS_COMB" in u else sorted(u)[0]
            print("        %s %d/%d (%d%%)"
                  % (key, u[key]["used"], u[key]["total"], u[key]["percent"]))
            if u[key]["percent"] >= UTIL_WARN_PERCENT:
                print("        warning: %s is %d%% full. Timing gets harder "
                      "and less repeatable as the part fills;"
                      % (key, u[key]["percent"]))
                print("        consider what this target can leave out "
                      "(its spec's defines).")

        if timing.get("not_routed"):
            # no bitstream, so nothing --allow-timing-fail could allow
            raise BuildError(
                "%s did not route: %s.\n\n"
                "  Each run was stopped after %d minutes (--pnr-minutes). "
                "Another nextpnr, more seeds\n"
                "  (--pnr-attempts), or a smaller design (its spec's defines) "
                "are what there is to try."
                % (target.name,
                   "; ".join("seed %s: %s" % (t["seed"] or "default",
                                              t["summary"]) for t in tries),
                   pnr_minutes))

        if timing["failed"] and not allow_timing_fail:
            names = ", ".join("%s (%.1f of %.1f MHz)"
                              % (c["clock"].rsplit("$", 1)[-1],
                                 c["achieved_mhz"], c["target_mhz"])
                              for c in timing["failing"])
            raise BuildError(
                "%s missed timing on %s.\n\n"
                "  %s\n\n"
                "  A bitstream that missed timing programs fine and then "
                "misbehaves intermittently, which is the worst thing to\n"
                "  put behind a download link. Look at the critical path "
                "with\n"
                "    make path BOARD=%s OUTDIR=%s\n"
                "  (OUTDIR because release builds do not share a directory "
                "with your development ones)\n"
                "  and either fix it or, if you have decided the margin is "
                "acceptable, rerun with --allow-timing-fail.\n"
                "  Seeds tried: %s (--pnr-attempts/--pnr-seeds to try "
                "others)."
                % (target.name, names, timing_summary(timing), board_lc,
                   outsub, ", ".join(str(t["seed"] or "default")
                                     for t in tries)))

        if gateware_only:
            print("  [4/4] the bitstream (--gateware-only: no flash image)")
            if dry:
                return result
            os.makedirs(outdir, exist_ok=True)
            dst = os.path.join(outdir, "zeitlos-%s-gateware.bit" % target.name)
            shutil.copy2(os.path.join(boutput, "soc.bit"), dst)
            result["artifacts"]["gateware"] = os.path.basename(dst)
            if target.dfu_base:
                # The one size limit a bitstream alone can break: checked
                # here, not when an image is made of it in another job.
                mkflashimg.build_dfu(lay, {"gateware": dst}, target.dfu_base)
            return result

        return build_image(root, target, version, outdir, software,
                           os.path.join(boutput, "soc.bit"), result, lay,
                           dry=dry, full_image=full_image)
