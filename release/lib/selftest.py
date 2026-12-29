#!/usr/bin/env python3
#
# Exercises the release pipeline without an FPGA toolchain.
#
# Everything from the generated zspec.vh through image assembly,
# manifest, notes and checksums is real code on real data; only the
# `make` calls are stubbed, and they are replaced by something that
# writes plausible artifacts (a bitstream of a believable size, a
# kernel, app binaries) so the assembler and the validators have
# something to be right or wrong about.
#
# Run from the repository root:  python3 release/lib/selftest.py
#

import sys as _sys

# No __pycache__. This tool runs once per invocation, so the bytecode
# cache saves nothing measurable -- and it is written into
# release/lib/, which made `git status` dirty as a side effect of
# running `zrelease check`, which then made `zrelease build` refuse to
# run. A check that its own tooling trips is a check people learn to
# pass --allow-dirty to, which defeats it.
#
# Belt and braces with the .gitignore entry: this way the file is never
# created, so a checkout that predates that entry behaves too.
_sys.dont_write_bytecode = True

import json
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

import build as build_mod          # noqa: E402
import layout as layout_mod        # noqa: E402
import mkflashimg                  # noqa: E402
import notes as notes_mod          # noqa: E402
import spec                        # noqa: E402

FAKE_PNR = """\
Info: Device utilisation:
Info:           TRELLIS_COMB: 18211/24288    74%
Info:            TRELLIS_FF:   4102/24288    16%
Info:          TRELLIS_RAMW:    204/ 3036     6%
Info:                DP16KD:     37/   56    66%
Info: Max frequency for clock '$glbnet$clk_48': 63.41 MHz (PASS at 48.00 MHz)
Info: Max frequency for clock '$glbnet$vid_clk': 138.02 MHz (PASS at 125.00 MHz)
"""

FAKE_PNR_FAIL = FAKE_PNR.replace("63.41 MHz (PASS at 48.00 MHz)",
                                 "41.02 MHz (FAIL at 48.00 MHz)")

# nextpnr reports Fmax twice -- once from a placement estimate, once
# after routing. Only the second describes the bitstream that was
# written. This log has a pessimistic first round that PASSES on
# re-route, plus a TRELLIS_IO_IN domain that fails in both: reading the
# whole file rather than the last round would fail a release on a
# number that routing already fixed.
FAKE_PNR_TWO_ROUNDS = """\
Info: Device utilisation:
Info:           TRELLIS_COMB: 19422/24288    79%
Info: Max frequency for clock '$glbnet$clk_48': 41.02 MHz (FAIL at 48.00 MHz)
Info: Max frequency for clock 'TRELLIS_IO_IN': 34.32 MHz (FAIL at 48.00 MHz)
Info: Routing complete.
Info: Max frequency for clock '$glbnet$clk_48': 63.41 MHz (PASS at 48.00 MHz)
Info: Max frequency for clock 'TRELLIS_IO_IN': 45.72 MHz (FAIL at 48.00 MHz)
Info: Program finished normally.
"""


def fake_run(pnr_text):
    """Replacement for build.run that writes what a real build would."""
    def _run(cmd, cwd, env=None, dry=False, echo=True):
        joined = " ".join(cmd)
        if "mkzar.py" in joined:
            # Let the real mkzar.py run -- it is part of what we test.
            return build_mod.__dict__["_real_run"](cmd, cwd, env, dry, False)
        outdir = next((c.split("=", 1)[1] for c in cmd
                       if c.startswith("OUTDIR=")), None)
        if outdir is None:
            board = next((c.split("=", 1)[1] for c in cmd
                          if c.startswith("BOARD=")), "lakritz").lower()
            outdir = os.path.join("output", board)
        out = os.path.join(ROOT, outdir)
        if {"zeitlos_pico", "soc", "pnr_again"} & set(cmd):
            os.makedirs(out, exist_ok=True)
            with open(os.path.join(out, "soc.bit"), "wb") as f:
                f.write(os.urandom(412 * 1024))
            with open(os.path.join(out, "pnr.log"), "w") as f:
                f.write(pnr_text)
        # `make jumploader` makes one only on a board whose Makefile block
        # sets JUMP -- asked of the real Makefile, as build.py asks it
        board_arg = next((c.split("=", 1)[1] for c in cmd if c.startswith("BOARD=")), "")
        if "jumploader" in cmd and build_mod.board_jumps(ROOT, board_arg.lower()):
            os.makedirs(out, exist_ok=True)
            with open(os.path.join(out, "jump.bit"), "wb") as f:
                f.write(os.urandom(162 * 1024))
        if "os" in cmd:
            os.makedirs(os.path.join(ROOT, "sw/os"), exist_ok=True)
            with open(os.path.join(ROOT, "sw/os/kernel.bin"), "wb") as f:
                f.write(os.urandom(118 * 1024))
        if "apps" in cmd:
            # every core app, each a third of its flash budget so the
            # real mkzar.py accepts it (random bytes do not compress,
            # so they are stored as they are)
            budgets = spec.core_budgets(ROOT)["budgets"]
            for app in fake_apps():
                p = os.path.join(ROOT, "sw/apps", app, app + ".bin")
                os.makedirs(os.path.dirname(p), exist_ok=True)
                size = budgets.get(app, (60 * 1024, 0))[0] // 3
                with open(p, "wb") as f:
                    f.write(struct.pack("<4sHHII", b"ZEXE", 1, 0, 0, 0)
                            + os.urandom(size))
        if "core-files" in cmd:
            # the files in flash (docs as text, wm's dock, repl's
            # examples): made for real -- python and cp, no toolchain
            return build_mod.__dict__["_real_run"](cmd, cwd, env, dry, False)
        return ""
    return _run


def fake_apps():
    """Every core app, as the Makefile lists them (CORE_APPS)."""
    return spec.core_apps(ROOT)[0]


def keep_aside(paths):
    """Move the developer's own builds out of the way of the fakes, so
    the test can put them back afterwards instead of deleting them.
    Returns {path: saved copy}."""
    saved = {}
    for p in paths:
        if os.path.isfile(p):
            q = p + ".selftest-saved"
            shutil.move(p, q)
            saved[p] = q
    return saved


def put_back(saved):
    for p, q in saved.items():
        if os.path.exists(p):
            os.unlink(p)
        shutil.move(q, p)


def cleanup(created):
    for p in created:
        if os.path.isdir(p):
            shutil.rmtree(p, ignore_errors=True)
        elif os.path.exists(p):
            os.unlink(p)


def main():
    os.chdir(ROOT)
    lay = layout_mod.load(ROOT)
    version = "0.0.2-selftest"
    out = os.path.join(ROOT, "release/dist", version)
    # Only output/releases -- NOT all of output/. This test builds three
    # targets and each one wipes its own directory, so cleaning up the
    # whole tree afterwards would delete a developer's working
    # bitstreams as the price of running the test suite.
    created = [out, os.path.join(ROOT, "output", "releases")]
    bins = [os.path.join(ROOT, "sw/apps", a, a + ".bin") for a in fake_apps()]
    bins.append(os.path.join(ROOT, "sw/os/kernel.bin"))
    created.extend(bins)
    saved = keep_aside(bins)

    build_mod._real_run = build_mod.run
    real_jumps = build_mod.board_jumps
    failures = []

    try:
        # --- 1. timing failure must stop the build --------------------
        print("== a target that missed timing is refused ==")
        build_mod.run = fake_run(FAKE_PNR_FAIL)
        t = spec.load_target(ROOT, "lakritz_gpio")
        soft = build_mod.build_software(ROOT, t.core_app_list())
        try:
            build_mod.build_target(ROOT, t, version, out, soft)
            failures.append("a FAIL-at timing report did not stop the build")
            print("   NOT REFUSED -- bug")
        except build_mod.BuildError as e:
            assert "missed timing" in str(e)
            print("   refused, as it should be")

        print("\n   ... and --allow-timing-fail overrides it")
        r = build_mod.build_target(ROOT, t, version, out, soft,
                                   allow_timing_fail=True)
        assert r["timing"]["failed"] is True
        print("   built, with timing recorded as failed in the manifest")

        # --- 1b. only the FINAL timing report counts ------------------
        print("\n== only the final timing report counts ==")
        import build as _b
        import tempfile as _tf
        with _tf.NamedTemporaryFile("w", suffix=".log", delete=False) as f:
            f.write(FAKE_PNR_TWO_ROUNDS)
            two = f.name
        t = _b.check_timing(two)
        if t["rounds"] != 2:
            failures.append("did not detect two timing reports")
        if len(t["clocks"]) != 2:
            failures.append("kept %d clocks; should keep only the final "
                            "round's 2" % len(t["clocks"]))
        if t["failed"]:
            failures.append("failed on a placement estimate that routing "
                            "then fixed")
        if not t["advisory"]:
            failures.append("TRELLIS_IO_IN was not treated as advisory")
        print("   %d reports found, last one used, %d clocks"
              % (t["rounds"], len(t["clocks"])))
        print("   clk_48 41.0 (est) -> 63.4 (routed): not a failure")
        print("   TRELLIS_IO_IN FAIL recorded as advisory, does not gate")
        st = _b.check_timing(two, strict_io_timing=True)
        if not st["failed"]:
            failures.append("--strict-io-timing did not gate on "
                            "TRELLIS_IO_IN")
        print("   --strict-io-timing gates on it: %s" % st["failed"])
        os.unlink(two)

        # --- 2. normal builds ----------------------------------------
        print("\n== building every target ==")
        build_mod.run = fake_run(FAKE_PNR)
        soft = build_mod.build_software(
            ROOT, spec.load_target(ROOT, "lakritz_gpio").core_app_list())
        results = []
        for name in ("lakritz_gpio", "mozart_ml1", "sergei_ml1"):
            t = spec.load_target(ROOT, name)
            results.append(build_mod.build_target(ROOT, t, version, out,
                                                  soft))

        # --- 2b. a board built with JUMP=1 is refused -----------------
        #
        # JUMP is opt-in (`make BOARD=x JUMP=1`, docs/zboot.md sec. 5) and
        # a release image never carries a jumploader: the gateware would
        # reload from past the first 2 MB, outside the image. build.py
        # refuses before place and route; here mozart_ml1 is made to look
        # like a board whose Makefile block sets JUMP.
        print("\n== a board built with JUMP=1 is refused ==")
        build_mod.board_jumps = lambda root, board: board == "mozart_ml1"
        try:
            build_mod.build_target(ROOT, spec.load_target(ROOT, "mozart_ml1"),
                                   version, os.path.join(out, "jump"), soft)
            failures.append("an image was built for mozart_ml1 with JUMP=1")
        except build_mod.BuildError as e:
            if "JUMP=1" not in str(e):
                failures.append("refused, but not for JUMP: %s" % e)
            else:
                print("   refused: %s" % str(e).split(" -- ")[0])
        finally:
            build_mod.board_jumps = real_jumps

        # --- 2c. --gateware-only: the bitstream and nothing else -------
        #
        # zrelease build --gateware-only passes no software (no kernel or
        # apps were built) and its own output directory; build_target
        # must get its arch without them, stop after the timing gate and
        # leave exactly the bitstream there.
        print("\n== --gateware-only: a bitstream, no image ==")
        gw_out = os.path.join(out, "gateware-only")
        r = build_mod.build_target(ROOT, spec.load_target(ROOT, "lakritz_gpio"),
                                   version, gw_out, None, gateware_only=True)
        made = sorted(os.listdir(gw_out))
        if made != ["zeitlos-lakritz_gpio-gateware.bit"]:
            failures.append("--gateware-only left %s, not just the bitstream"
                            % made)
        elif r["artifacts"] != {"gateware": made[0]}:
            failures.append("--gateware-only recorded %s" % r["artifacts"])
        else:
            print("   %s, and nothing else" % made[0])

        # --- 2d. a seed that never routes -----------------------------
        #
        # The first run is stopped by the time limit (make reports
        # timeout's 124), the second seed routes: the target is built,
        # with that seed recorded. When none routes there is no
        # bitstream, and --allow-timing-fail must not pretend otherwise.
        print("\n== a seed that does not route ==")
        ok_run = fake_run(FAKE_PNR)

        def stuck(until):
            calls = []

            def _run(cmd, cwd, env=None, dry=False, echo=True):
                if "PNR_LIMIT=timeout 60m" in cmd:
                    calls.append(cmd)
                    if len(calls) <= until:
                        o = os.path.join(ROOT, "output/releases/lakritz")
                        os.makedirs(o, exist_ok=True)
                        open(os.path.join(o, "soc.json"), "w").close()
                        raise build_mod.BuildError(
                            "command failed: make\n\nmake: *** [Makefile:1: "
                            "output/releases/lakritz/soc.config] Error 124")
                    os.makedirs(os.path.join(ROOT, "output/releases/lakritz"),
                                exist_ok=True)
                    with open(os.path.join(ROOT, "output/releases/lakritz",
                                           "pnr.log"), "w") as f:
                        f.write(FAKE_PNR)
                    return ""
                return ok_run(cmd, cwd, env, dry, echo)
            return _run

        t = spec.load_target(ROOT, "lakritz_gpio")
        build_mod.run = stuck(1)
        r = build_mod.build_target(ROOT, t, version, gw_out, None,
                                   gateware_only=True)
        seeds = [(a["seed"], a["passed"]) for a in r["pnr"]["attempts"]]
        if seeds != [(None, False), (2, True)] or r["timing"]["failed"]:
            failures.append("a stuck seed was not followed by the next: %s"
                            % seeds)
        else:
            print("   stopped, and seed 2 built it")
        # ... and a bitstream too large for the board's DFU image is
        # refused here, not when the release is assembled.
        build_mod.run = ok_run
        real_dfu = build_mod.mkflashimg.build_dfu

        def small(lay, parts, base):
            raise build_mod.mkflashimg.ImageError("too large for DFU")
        build_mod.mkflashimg.build_dfu = small
        try:
            build_mod.build_target(ROOT, t, version, gw_out, None,
                                   gateware_only=True)
            failures.append("--gateware-only did not check the DFU size")
        except build_mod.mkflashimg.ImageError:
            print("   too large for its DFU image: refused with the bitstream")
        finally:
            build_mod.mkflashimg.build_dfu = real_dfu
        build_mod.run = stuck(9)
        try:
            build_mod.build_target(ROOT, t, version, gw_out, None,
                                   gateware_only=True, allow_timing_fail=True)
            failures.append("a target no seed routed was built")
        except build_mod.BuildError as e:
            if "did not route" not in str(e):
                failures.append("wrong refusal of an unrouted target: %s" % e)
            else:
                print("   no seed routes: refused, --allow-timing-fail or not")
        build_mod.run = fake_run(FAKE_PNR)

        # --- 3. the images really do contain what they claim ----------
        print("\n== image contents ==")
        L = {r.key: r for r in lay["regions"]}
        for res in results:
            img_path = os.path.join(out, res["artifacts"]["flash_image"])
            with open(img_path, "rb") as f:
                img = f.read()
            checks = [
                ("ZAR magic at the core-app offset",
                 img[L["apps"].offset:L["apps"].offset + 4] == b"ZAR2"),
                ("kernel at its offset",
                 img[L["kernel"].offset:L["kernel"].offset + 4]
                 != b"\xff" * 4),
                ("trimmed, not padded to 2MB",
                 len(img) < lay["flash_size"]),
            ]
            # the jumploader: in the image at its offset, and shipped on
            # its own, byte for byte the same
            jl = res["artifacts"].get("jumploader")
            if jl:
                with open(os.path.join(out, jl), "rb") as f:
                    jd = f.read()
                checks.append(("jumploader at 0x%06x, and shipped as %s" % (L["jump"].offset, jl),
                               img[L["jump"].offset:L["jump"].offset + len(jd)] == jd))
                dfu = res["artifacts"].get("dfu_image")
                if dfu:
                    with open(os.path.join(out, dfu), "rb") as f:
                        dd = f.read()
                    o = L["jump"].offset - res["dfu_base"]
                    checks.append(("jumploader in the DFU image too", dd[o:o + len(jd)] == jd))
            elif build_mod.board_jumps(ROOT, res["board"].lower()):
                checks.append(("a jumploader board ships a jumploader", False))
            bad = [n for n, ok in checks if not ok]
            print("   %-42s %s" % (res["artifacts"]["flash_image"],
                                   "ok" if not bad else "FAILED: %s" % bad))
            failures.extend(bad)

        # --- 4. one archive, every board ------------------------------
        #
        # net links both NIC drivers and chooses at runtime, so the core
        # app archive no longer varies. If these ever diverge again,
        # the single zeitlos-apps.zar asset is wrong for some board.
        print("\n== the core app archive is the same everywhere ==")
        first = results[0]["core_apps"]
        for res in results:
            same = res["core_apps"] == first
            print("   %-16s nic=%-9s core apps: %-22s %s"
                  % (res["target"], res.get("nic"),
                     ",".join(res["core_apps"]),
                     "ok" if same else "DIFFERS"))
            if not same:
                failures.append("%s ships a different core app set"
                                % res["target"])
        if "net" not in first:
            failures.append("net is not in the core app archive")

        # --- 5. notes and manifest -----------------------------------
        print("\n== notes and manifest ==")
        sdcard = [
            {"file": "zeitlos.img.gz", "variant": "base",
             "packs": ["zdocs"], "bytes": 1204423,
             "image_bytes": 64 * 1024 * 1024, "needs_8gb": False,
             "files": ["files", "text", "read", "opt/ark/zdocs/"]},
            {"file": "zeitlos-arkmedium.img.gz", "variant": "arkmedium",
             "packs": ["zdocs", "arkmed"], "bytes": 612000000,
             "image_bytes": 1728 * 1024 * 1024, "needs_8gb": False,
             "files": ["files", "opt/ark/zdocs/", "opt/ark/arkmed/"]},
        ]
        man = notes_mod.manifest(version, "deadbeef" * 5, False, results,
                                 sdcard, lay, "abc123")
        notes_mod.write(os.path.join(out, "MANIFEST.json"), man)
        text = notes_mod.notes(version, "deadbeef" * 5, results, sdcard, lay)
        notes_mod.write(os.path.join(out, "NOTES.md"), text)
        rt = notes_mod.asset_readme(version, "deadbeef" * 5, results, sdcard,
                                    lay)
        notes_mod.write(os.path.join(out, "README.txt"), rt)
        for must in ("zeitlos-mozart_ml1.img", "RMII", "FLASH LAYOUT",
                     "zeitlos.img.gz", "zeitlos-arkmedium.img.gz",
                     "fits a 4 GB card", "Ark Medium"):
            if must not in rt:
                failures.append("README.txt is missing %r" % must)
        print("   README.txt describes every asset")
        print("\n---- README.txt ----\n")
        print(rt)

        reloaded = json.load(open(os.path.join(out, "MANIFEST.json")))
        assert len(reloaded["targets"]) == len(results)
        assert reloaded["targets"][0]["defines"]["MEM"] == "32"
        print("   MANIFEST.json round-trips, %d targets, defines recorded"
              % len(reloaded["targets"]))

        for must in ("openFPGALoader", "## Flashing", "## Flash layout",
                     "0x128000", "Block RAM", "DP16KD 37/56"):
            if must not in text:
                failures.append("NOTES.md is missing %r" % must)
        print("   NOTES.md contains the flash commands and the layout")

        print("\n---- NOTES.md ----\n")
        print(text)

    finally:
        build_mod.run = build_mod._real_run
        build_mod.board_jumps = real_jumps
        cleanup(created)
        put_back(saved)

    print("\n==================")
    if failures:
        print("%d FAILURE(S):" % len(failures))
        for f in failures:
            print("  - %s" % f)
        return 1
    print("all self-tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
