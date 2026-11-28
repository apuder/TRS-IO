`timescale 1ns/1ps

module led_controller_tb;
  reg clk = 0;
  always #5.952 clk = ~clk;

  reg update = 0;
  reg [2:0] color = 0;
  wire old_red, old_green, old_blue;
  wire new_red, new_green, new_blue;
  assign (weak0, weak1) old_green = 1'b0;
  assign (weak0, weak1) old_blue = 1'b0;
  assign (weak0, weak1) new_green = 1'b0;
  assign (weak0, weak1) new_blue = 1'b0;
  pullup (new_green);
  pullup (new_blue);

  led_controller old_board(.clk(clk), .update(update), .brightness_update(1'b0),
                           .brightness(8'd0), .red(color[0]), .green(color[1]),
                           .blue(color[2]), .led_red(old_red),
                           .led_green(old_green), .led_blue(old_blue));
  led_controller new_board(.clk(clk), .update(update), .brightness_update(1'b0),
                           .brightness(8'd0), .red(color[0]), .green(color[1]),
                           .blue(color[2]), .led_red(new_red),
                           .led_green(new_green), .led_blue(new_blue));

  reg ws_update = 0;
  reg [7:0] red = 0, green = 0, blue = 0;
  wire data_out;
  ws2812b driver(clk, ws_update, red, green, blue, data_out);

  task set_color(input [2:0] value);
    begin
      @(negedge clk);
      color = value;
      update = 1;
      @(negedge clk);
      update = 0;
    end
  endtask

  task set_ws(input [7:0] r, input [7:0] g, input [7:0] b);
    begin
      @(negedge clk);
      red = r;
      green = g;
      blue = b;
      ws_update = 1;
      @(negedge clk);
      ws_update = 0;
    end
  endtask

  task automatic check_frame(input [23:0] expected, input integer board);
    integer bit_num, cycle, high_cycles;
    reg actual;
    begin
      if (board == 0) @(posedge data_out);
      else @(posedge new_red);
      for (bit_num = 23; bit_num >= 0; bit_num = bit_num - 1) begin
        high_cycles = expected[bit_num] ? 60 : 30;
        for (cycle = 0; cycle < 105; cycle = cycle + 1) begin
          @(negedge clk);
          actual = board == 0 ? data_out : new_red;
          if (actual !== (cycle < high_cycles))
            $fatal(1, "frame mismatch board=%0d bit=%0d cycle=%0d actual=%b",
                   board, bit_num, cycle, actual);
        end
      end
    end
  endtask

  realtime last_fall = 0;
  always @(negedge data_out) last_fall = $realtime;

  initial begin
    fork
      begin : controller_test
        integer i, red_count, green_count, blue_count;
        set_color(3'b101);
        repeat (1100) @(negedge clk);
        if (old_board.color !== 3'b101)
          $fatal(1, "early command lost on original board");
        if (!new_board.is_ws2812b || old_board.is_ws2812b)
          $fatal(1, "board detection failed");
        if (new_green !== 1'b1 || new_blue !== 1'b1)
          $fatal(1, "WS2812B detection pins are not released");

        for (i = 0; i < 8; i = i + 1) begin
          set_color(i);
          red_count = 0;
          green_count = 0;
          blue_count = 0;
          repeat (100) begin
            @(negedge clk);
            if (old_red !== 1'b0 && old_red !== 1'b1 ||
                old_green !== 1'b0 && old_green !== 1'b1 ||
                old_blue !== 1'b0 && old_blue !== 1'b1)
              $fatal(1, "unknown original board output");
            red_count = red_count + old_red;
            green_count = green_count + old_green;
            blue_count = blue_count + old_blue;
          end
          if (red_count != (i[0] ? 75 : 0) ||
              green_count != (i[1] ? 75 : 0) ||
              blue_count != (i[2] ? 75 : 0))
            $fatal(1, "original board PWM mismatch %0d: %0d %0d %0d",
                   i, red_count, green_count, blue_count);
        end
      end
      begin
        check_frame(24'hbfbfbf, 1);
      end
      begin : serial_test
        realtime previous_fall;
        set_ws(8'h96, 8'h35, 8'hc3);
        fork
          check_frame(24'h3596c3, 0);
          begin
            @(posedge data_out);
            set_ws(8'h12, 8'h34, 8'h56);
            set_ws(8'hab, 8'hcd, 8'hef);
          end
        join
        previous_fall = last_fall;
        fork
          check_frame(24'hcdabef, 0);
          begin
            @(posedge data_out);
            if ($realtime - previous_fall < 280000.0)
              $fatal(1, "reset low interval too short");
          end
        join
        repeat (26000) @(negedge clk);
        if (data_out !== 1'b0)
          $fatal(1, "data line not idle low");
      end
    join
    $display("LED controller and WS2812B tests passed");
    $finish;
  end

  initial begin
    #3000000;
    $fatal(1, "test timed out");
  end
endmodule
