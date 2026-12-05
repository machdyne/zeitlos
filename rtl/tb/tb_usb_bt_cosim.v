/*
 * Zeitlos SOC -- simulation only.
 *
 * Bluetooth dongle co-simulation: the REAL sw/apps/usb driver built
 * with usbh_bt.c (-DUSBH_BT), against the REAL rtl/usb gateware --
 * whose RAW slots must HOLD for this to work at all -- and a dongle
 * model shaped like a CSR8510 (tb_usb_device.v with BT=1). See
 * docs/bluetooth.md.
 *
 * A low-speed mouse polls on port 1 throughout, as in the other
 * benches, so its slot shares the scheduler with the dongle's two.
 *
 *   enumerate   class E0/01/01 found on interface 0, two RAW slots
 *               with HOLD; the mouse keeps its own
 *   commands    lengths either side of the control endpoint's 64 bytes,
 *               up to the largest HCI command (258), byte for byte
 *   events      every length that matters: no parameters, one byte
 *               short of a packet, an exact packet (then a zero-length
 *               one), one over, the largest (257)
 *   ACL         the same, both ways, up to the slot's 1028
 *   interleaved events and ACL at once, each kept in order
 *   flow        more events than the ring holds, bt not reading: the
 *               dongle waits (NAKs), nothing is lost, all arrive when
 *               bt reads
 *   malformed   a packet longer than a slot: dropped, counted, and the
 *               next one is intact
 *   no reader   packets are read and dropped, the dongle never stalls
 *   unplug      the dongle goes, its slots are freed; plugged back in,
 *               it binds again with a new generation
 */

`timescale 1ns/1ps

// Line-transition skew for the device models, in nanoseconds.
// Override with -DDEV_SKEW=20 to reproduce real silicon.
`ifndef DEV_SKEW
`define DEV_SKEW 0
`endif
// Separate, because the spec limits differ by a factor of six:
// +-2500 ppm at full speed, +-15000 ppm at low speed.
`ifndef DEV_PPM_FS
`define DEV_PPM_FS 0
`endif
`ifndef DEV_PPM_LS
`define DEV_PPM_LS 0
`endif

module tb_usb_bt_cosim;

    reg clk;
    reg rst;

    reg [10:0] wb_adr;
    reg [31:0] wb_wdat;
    wire [31:0] wb_rdat;
    reg wb_we;
    reg [3:0] wb_sel;
    reg wb_stb;
    reg wb_cyc;
    wire wb_ack;
    wire usb_int;

    wire [1:0] dp;
    wire [1:0] dm;

    wire [9:0] curs_x0, curs_y0, curs_x1, curs_y1;
    wire [1:0] typ0, typ1;
    wire hid0_int, hid1_int;

    reg att_fs;
    reg att_ls;

    // VPI handshake
    integer q_valid, q_we, q_adr, q_wdat, q_bw;
    integer rdat;
    integer guard;
    integer errors;
    integer i;
    integer cx;
    integer rc, bad, first_bad, fails, n;
    integer tmp, tmp2;
    time t0;
    integer wa, lane, k;
    integer gen0;            // bus_cycle / run_for scratch

    assign (highz1, weak0) dp[0] = 1'b0;
    assign (highz1, weak0) dm[0] = 1'b0;
    assign (highz1, weak0) dp[1] = 1'b0;
    assign (highz1, weak0) dm[1] = 1'b0;

    initial clk = 1'b0;
    always #10.4167 clk = ~clk;      // 48 MHz

    usb_host #(
        .PORTS(2),
        .T_MS(32'd20),
        .DEBOUNCE_MS(32'd100),
        .RESET_MS(32'd10),
        .RECOVERY_MS(32'd10),
        .T_FRAME(32'd48000)
    ) dut (
        .wb_clk_i(clk),
        .wb_rst_i(rst),
        .wb_adr_i(wb_adr),
        .wb_dat_i(wb_wdat),
        .wb_dat_o(wb_rdat),
        .wb_we_i(wb_we),
        .wb_sel_i(wb_sel),
        .wb_stb_i(wb_stb),
        .wb_ack_o(wb_ack),
        .wb_cyc_i(wb_cyc),
        .usb_dp(dp),
        .usb_dm(dm),
        .curs_x0(curs_x0), .curs_y0(curs_y0),
        .curs_x1(curs_x1), .curs_y1(curs_y1),
        .typ0(typ0), .typ1(typ1),
        .hid0_int_o(hid0_int), .hid1_int_o(hid1_int),
        .int_o(usb_int)
    );

    // SKEW_NS reproduces the one-sample SE1 real devices emit at every
    // transition -- see tb_usb_device.v. Without it this harness
    // cannot see the receive failure that stopped every full-speed
    // device on hardware, which is how three separate attempts at
    // fixing the receiver were evaluated against a test that could not
    // fail.
    tb_usb_device #(.MODE(0), .MPS0(64), .BT(1), .SKEW_NS(`DEV_SKEW),
                   .CLK_PPM(`DEV_PPM_FS)) dev (
        .dp(dp[0]), .dm(dm[0]), .attach(att_fs)
    );

    // Port 1: low speed, wired directly, so inverted polarity. Mixing
    // the two speeds across the two ports at once is the case where a
    // shared SIE has to reconfigure itself per transaction -- and
    // where a bug would look like one port working and the other not.
    tb_usb_device #(.MODE(1), .MPS0(8), .SKEW_NS(`DEV_SKEW),
                   .CLK_PPM(`DEV_PPM_LS)) dev1 (
        .dp(dp[1]), .dm(dm[1]), .attach(att_ls)
    );


    // -- bus contention: the host and a device driving at once --
    //
    // Shows as x on the wire. Every bench passed with it present:
    // the models tolerate it, a real hub does not. After a low-speed
    // transaction a full-speed SOF started while the device was still
    // driving its EOP; see gap_limit in rtl/usb/usb_xact.v.
    integer xcount;
    initial xcount = 0;
    always @(dp[0] or dm[0])
        if (dp[0] === 1'bx || dm[0] === 1'bx) begin
            xcount = xcount + 1;
            if (xcount <= 4)
                $display("[wire %0t] CONTENTION on port 0", $time);
        end
    always @(dp[1] or dm[1])
        if (dp[1] === 1'bx || dm[1] === 1'bx) begin
            xcount = xcount + 1;
            if (xcount <= 4)
                $display("[wire %0t] CONTENTION on port 1", $time);
        end


    // -- SOF on time --
    //
    // A hub times each 1 ms frame from our SOFs and cuts traffic still
    // running at its end, so the SOF must start at the frame tick, not
    // whenever the engine next goes idle. Before the end-of-frame guard
    // (usb_host.v) it went out up to 207 us late here, and on hardware
    // every transfer crossing a frame boundary behind a hub failed.
    integer sof_late_ns, sof_late_max, sof_late_n;
    time sof_tick_t;
    reg sof_tick_seen, sof_busy_q;
    initial begin
        sof_late_max = 0; sof_late_n = 0; sof_tick_seen = 0; sof_busy_q = 0;
    end
    always @(posedge clk) begin
        sof_busy_q <= dut.x_busy;
        if (dut.frame_tick) begin
            sof_tick_t = $time;
            sof_tick_seen = 1;
        end
        if (sof_tick_seen && dut.x_busy && !sof_busy_q && dut.sched_is_sof) begin
            sof_late_ns = $time - sof_tick_t;
            if (sof_late_ns > sof_late_max) sof_late_max = sof_late_ns;
            if (sof_late_ns > 2000) sof_late_n = sof_late_n + 1;
            sof_tick_seen = 0;
        end
    end
    // ---------------------------------------------------------------
    // one Wishbone cycle on the driver's behalf
    // ---------------------------------------------------------------
    //
    // The driver works in byte addresses in the 0xc nibble; the block
    // takes the word-shifted address rtl/sysctl.v hands its slaves.
    // Byte accesses to the packet buffer become a word cycle with one
    // lane selected, which is what a RISC-V sb/lb produces on this bus.

    task bus_cycle;
        input integer a;
        input integer we;
        input integer wd;
        input integer bw;
        begin
            wa = (a & 32'h0fffffff) >> 2;
            lane = a & 3;

            @(posedge clk);
            wb_adr <= wa[10:0];
            wb_we <= we[0];
            if (we && bw) begin
                wb_sel <= (4'b0001 << lane);
                wb_wdat <= wd << (8 * lane);
            end else begin
                wb_sel <= 4'hf;
                wb_wdat <= wd;
            end
            wb_stb <= 1'b1;
            wb_cyc <= 1'b1;
            @(posedge clk);
            guard = 0;
            while (!wb_ack && guard < 1000) begin
                @(posedge clk);
                guard = guard + 1;
            end
            if (guard >= 1000) begin
                $display("  FAIL bus timeout at %08x", a);
                errors = errors + 1;
            end
            if (bw) rdat = (wb_rdat >> (8 * lane)) & 32'hff;
            else rdat = wb_rdat;
`ifdef COSIM_TRACE
            $display("[bus %0t] %s %08x = %08x", $time,
                     we ? "WR" : "RD", a, we ? wd : rdat);
`endif
            wb_stb <= 1'b0;
            wb_cyc <= 1'b0;
            wb_we <= 1'b0;
        end
    endtask

    // Run the driver until it has nothing more to do this step,
    // servicing every bus cycle it asks for.
    task driver_step;
        begin
            $usbh_step(q_valid, q_we, q_adr, q_wdat, q_bw);
            while (q_valid) begin
                bus_cycle(q_adr, q_we, q_wdat, q_bw);
                $usbh_done(rdat, q_valid, q_we, q_adr, q_wdat, q_bw);
            end
        end
    endtask

    // The kernel calls z_usbh_poll() from the ~732 Hz ktimer and from
    // the IRQ 9 handler. Here one step per 64 clocks stands in for
    // both -- the point is that it is periodic and infrequent, not
    // that it is either source.
    task run_for;
        input integer steps;
        begin
            for (k = 0; k < steps; k = k + 1) begin
                driver_step;
                $usbh_tick;
                repeat (64) @(posedge clk);
            end
        end
    endtask

    task check;
        input [255:0] name;
        input integer got;
        input integer want;
        begin
            if (got !== want) begin
                $display("  FAIL %0s: got %0d want %0d", name, got, want);
                errors = errors + 1;
            end else begin
                $display("  ok   %0s = %0d", name, got);
            end
        end
    endtask

    // ---------------------------------------------------------------


    task bt_op;
        input integer op;
        input integer arg;
        begin
            $usbh_msc_arm(op, arg);
            driver_step;
            $usbh_msc_result(rc, bad, first_bad);
        end
    endtask

    // Polls and time: n steps 0.1 ms apart (a frame is 1 ms).
    task frames;
        input integer n;
        begin
            for (k = 0; k < n; k = k + 1) begin
                driver_step;
                $usbh_tick;
                repeat (4800) @(posedge clk);
            end
        end
    endtask

    task cmd_one;
        input integer len;
        input integer seed;
        begin
            tmp = dev.bt_cmds;
            tmp2 = dev.bt_cmd_bad;
            bt_op(20, len | (seed << 16));
            if (rc != 0 || dev.bt_cmds != tmp + 1 || dev.bt_cmd_last != len ||
                dev.bt_cmd_bad != tmp2 || dev.bt_cmd[0] !== seed[7:0]) begin
                $display("  FAIL command %0d bytes: rc %0d, cmds +%0d, len %0d, bad +%0d",
                         len, rc, dev.bt_cmds - tmp, dev.bt_cmd_last, dev.bt_cmd_bad - tmp2);
                errors = errors + 1;
            end else begin
                $display("  ok   command %0d bytes", len);
            end
        end
    endtask

    task acl_out_one;
        input integer len;
        input integer seed;
        begin
            tmp = dev.bt_out_pkts;
            tmp2 = dev.bt_out_bad;
            bt_op(21, len | (seed << 16));
            repeat (200) @(posedge clk);
            if (rc != 0 || dev.bt_out_pkts != tmp + 1 || dev.bt_out_last != len ||
                dev.bt_out_bad != tmp2) begin
                $display("  FAIL acl out %0d bytes: rc %0d, packets +%0d, last %0d, bad +%0d",
                         len, rc, dev.bt_out_pkts - tmp, dev.bt_out_last, dev.bt_out_bad - tmp2);
                errors = errors + 1;
            end else begin
                $display("  ok   acl out %0d bytes", len);
            end
        end
    endtask

    // Take everything the ring has, polling meanwhile, until `want`
    // packets have come or `limit` steps have passed.
    integer got_e, got_a, got_bad, last_seed;
    task take_all;
        input integer want;
        input integer limit;
        begin
            got_e = 0; got_a = 0; got_bad = 0;
            for (n = 0; n < limit && got_e + got_a < want; n = n + 1) begin
                bt_op(22, 0);
                got_e = got_e + (rc & 255);
                got_a = got_a + (rc >> 8);
                got_bad = got_bad + bad;
                if (rc) last_seed = first_bad;
                frames(1);
            end
        end
    endtask

    initial begin

        errors = 0;
        rst = 1'b1;
        wb_adr = 11'd0;
        wb_wdat = 32'd0;
        wb_we = 1'b0;
        wb_sel = 4'd0;
        wb_stb = 1'b0;
        wb_cyc = 1'b0;
        att_fs = 1'b0;
        att_ls = 1'b0;

        #1;
        dev1.cfgd[33] = 8'h01;

        repeat (20) @(posedge clk);
        rst = 1'b0;
        repeat (20) @(posedge clk);

        $display("");
        $display("== bt cosim: real driver, real gateware ==");

        run_for(4);
        att_ls = 1'b1;
        run_for(12000);
        check("mouse bound", typ0, 2);

        att_fs = 1'b1;
        run_for(14000);

        $display("");
        $display("== enumeration ==");
        bt_op(19, 0);
        check("present and usable", rc, 3);
        gen0 = first_bad;
        check("RAW slot 1: HOLD", dut.poll_b[1][20], 1);
        check("RAW slot 2: HOLD", dut.poll_b[2][20], 1);
        check("RAW slot 1: mode", dut.poll_b[1][13:11], 1);
        $usbh_msc_arm(4, 0);            // lsusb into the log
        driver_step;
        bt_op(23, 1);                   // bt reads the ring
        bt_op(22, 0);
        check("idle: nothing", rc, 0);

        $display("");
        $display("== commands ==");
        cmd_one(3, 1);                  // no parameters
        cmd_one(4, 2);
        cmd_one(63, 3);
        cmd_one(64, 4);                 // exactly one packet
        cmd_one(65, 5);
        cmd_one(128, 6);
        cmd_one(258, 7);                // the largest HCI command
        check("command data stage short", dev.bt_cmd_short, 0);

        $display("");
        $display("== events ==");
        bt_op(24, 0);                   // clear the wake flag
        dev.bt_evt_push(2, 8'h10);      // no parameters
        dev.bt_evt_push(15, 8'h11);
        dev.bt_evt_push(16, 8'h12);     // exact: then a zero-length packet
        dev.bt_evt_push(17, 8'h13);
        frames(40);
        bt_op(24, 0);
        check("bt woken", rc, 1);
        take_all(4, 200);
        check("events taken", got_e, 4);
        check("events wrong", got_bad, 0);
        check("last event's seed", last_seed, 8'h13);
        dev.bt_evt_push(32, 8'h14);
        dev.bt_evt_push(33, 8'h15);
        dev.bt_evt_push(257, 8'h16);    // the largest: 2 + 255
        take_all(3, 400);
        check("long events taken", got_e, 3);
        check("long events wrong", got_bad, 0);
        check("last long event", last_seed, 8'h16);

        $display("");
        $display("== ACL in ==");
        dev.bt_acl_push(4, 8'h20);      // header only
        dev.bt_acl_push(10, 8'h21);
        dev.bt_acl_push(64, 8'h22);     // exact: then a zero-length packet
        dev.bt_acl_push(65, 8'h23);
        dev.bt_acl_push(128, 8'h24);
        dev.bt_acl_push(1028, 8'h25);   // the largest a slot holds
        take_all(6, 600);
        check("acl taken", got_a, 6);
        check("acl wrong", got_bad, 0);
        check("last acl seed", last_seed, 8'h25);

        $display("");
        $display("== interleaved ==");
        for (i = 0; i < 6; i = i + 1) begin
            dev.bt_evt_push(5 + i * 7, 8'h30 + i);
            dev.bt_acl_push(20 + i * 30, 8'h40 + i);
        end
        take_all(12, 600);
        check("events", got_e, 6);
        check("acl", got_a, 6);
        check("wrong", got_bad, 0);

        $display("");
        $display("== flow: the ring full, bt not reading ==");
        tmp = dev.bt_evts_sent;
        for (i = 0; i < 12; i = i + 1) dev.bt_evt_push(40, 8'h50 + i);
        frames(300);
        tmp2 = dev.bt_evts_sent - tmp;
        $display("  (%0d of 12 left the dongle while bt was not reading)", tmp2);
        check("dongle held the rest", (tmp2 < 12) ? 1 : 0, 1);
        bt_op(19, 0);
        check("nothing dropped", bad, 0);
        take_all(12, 800);
        check("all 12 arrive", got_e, 12);
        check("in order, intact", got_bad, 0);
        check("the last is the 12th", last_seed, 8'h5b);
        // The ACL ring holds two: five, with events between them.
        tmp = dev.bt_acls_sent;
        for (i = 0; i < 5; i = i + 1) begin
            dev.bt_acl_push(100 + i, 8'h58 + i);
            dev.bt_evt_push(6, 8'h68 + i);
        end
        frames(200);
        tmp2 = dev.bt_acls_sent - tmp;
        $display("  (%0d of 5 ACL left the dongle while bt was not reading)", tmp2);
        check("ACL held back", (tmp2 < 5) ? 1 : 0, 1);
        take_all(10, 600);
        check("all 5 ACL arrive", got_a, 5);
        check("all 5 events arrive", got_e, 5);
        check("intact", got_bad, 0);

        $display("");
        $display("== ACL out ==");
        acl_out_one(4, 8'h60);
        acl_out_one(10, 8'h61);
        acl_out_one(64, 8'h62);
        acl_out_one(65, 8'h63);
        acl_out_one(128, 8'h64);
        acl_out_one(1028, 8'h65);
        check("duplicate OUT", dev.bt_out_dup, 0);

        $display("");
        $display("== malformed: longer than a slot ==");
        bt_op(19, 0);
        tmp = bad;
        dev.bt_acl_push(1100, 8'h70);
        dev.bt_acl_push(30, 8'h71);
        take_all(1, 500);
        bt_op(19, 0);
        check("dropped and counted", bad - tmp, 1);
        check("the next one intact", got_a, 1);
        check("...and it is the next", last_seed, 8'h71);
        check("...wrong", got_bad, 0);

        $display("");
        $display("== no reader ==");
        bt_op(23, 0);
        tmp = dev.bt_evts_sent;
        for (i = 0; i < 8; i = i + 1) dev.bt_evt_push(20, 8'h80 + i);
        frames(300);                    // two packets each, a frame apart
        check("all read and dropped", dev.bt_evts_sent - tmp, 8);
        bt_op(23, 1);
        bt_op(22, 0);
        check("nothing kept for later", rc, 0);

        $display("");
        $display("== unplug and replug ==");
        dev.bt_acl_push(200, 8'h88);    // unplugged in the middle of this
        frames(2);
        att_fs = 1'b0;
        run_for(3000);
        // A fresh dongle starts with nothing queued.
        dev.bt_ah = dev.bt_at; dev.bt_aptr = 0; dev.bt_azlp = 0;
        dev.bt_eh = dev.bt_et; dev.bt_eptr = 0; dev.bt_ezlp = 0;
        bt_op(19, 0);
        check("gone", rc, 0);
        check("its slots freed", dut.poll_a[1][30] | dut.poll_a[2][30], 0);
        att_fs = 1'b1;
        run_for(14000);
        bt_op(19, 0);
        check("back", rc, 3);
        check("a new generation", (first_bad > gen0) ? 1 : 0, 1);
        cmd_one(10, 8'h90);
        dev.bt_evt_push(20, 8'h91);
        take_all(1, 200);
        check("event after replug", got_e, 1);
        check("...intact", got_bad, 0);

        $display("");
        $display("== protocol ==");
        check("bt: SOFs late >2us", sof_late_n, 0);
        $display("  (latest SOF: %0d ns after its frame tick)", sof_late_max);
        check("bt: bus contention", xcount, 0);
        check("mouse still bound", (typ0 == 2 || typ1 == 2) ? 1 : 0, 1);
        $display("  (zero-length packets sent by the model: %0d)", dev.bt_zlps);

        $display("");
        if (errors == 0) $display("PASS -- bt cosim ok");
        else $display("FAIL -- %0d check(s) failed", errors);
        $display("");
        $finish;
    end

endmodule
