`timescale 1ns/1ps

module led_brightness_tb;
  reg clk = 0;
  always #5.952 clk = ~clk;
  reg update = 0, brightness_update = 0;
  reg [7:0] brightness = 0;
  reg [2:0] color = 0;
  wire old_red, old_green, old_blue, new_red, new_green, new_blue;
  pulldown (old_green);
  pulldown (old_blue);
  pullup (new_green);
  pullup (new_blue);

  led_controller old_board(
    .clk(clk), .update(update), .brightness_update(brightness_update),
    .brightness(brightness), .red(color[0]), .green(color[1]), .blue(color[2]),
    .led_red(old_red), .led_green(old_green), .led_blue(old_blue));
  led_controller new_board(
    .clk(clk), .update(update), .brightness_update(brightness_update),
    .brightness(brightness), .red(color[0]), .green(color[1]), .blue(color[2]),
    .led_red(new_red), .led_green(new_green), .led_blue(new_blue));

  task set_color(input [2:0] value);
    begin
      @(negedge clk);
      color = value;
      update = 1;
      @(negedge clk);
      update = 0;
    end
  endtask

  task set_brightness(input [7:0] value);
    begin
      @(negedge clk);
      brightness = value;
      brightness_update = 1;
      @(negedge clk);
      brightness_update = 0;
    end
  endtask

  task check_pwm(input integer duty, input [2:0] expected_color);
    integer i, r, g, b;
    begin
      r = 0; g = 0; b = 0;
      for (i = 0; i < 100; i = i + 1) begin
        @(negedge clk);
        if ((^{old_red, old_green, old_blue}) === 1'bx)
          $fatal(1, "unknown PWM output");
        r = r + old_red;
        g = g + old_green;
        b = b + old_blue;
      end
      if (r != (expected_color[0] ? duty : 0) ||
          g != (expected_color[1] ? duty : 0) ||
          b != (expected_color[2] ? duty : 0))
        $fatal(1, "PWM mismatch at %0d%%: %0d %0d %0d", duty, r, g, b);
    end
  endtask

  task check_frame(input [23:0] expected);
    integer bit_num, cycle, high_cycles;
    begin
      @(posedge new_red);
      for (bit_num = 23; bit_num >= 0; bit_num = bit_num - 1) begin
        high_cycles = expected[bit_num] ? 60 : 30;
        for (cycle = 0; cycle < 105; cycle = cycle + 1) begin
          @(negedge clk);
          if (new_red !== (cycle < high_cycles))
            $fatal(1, "frame mismatch bit=%0d cycle=%0d", bit_num, cycle);
        end
      end
    end
  endtask

  integer level;
  initial begin
    set_color(3'b101);
    repeat (1100) @(negedge clk);
    check_pwm(75, 3'b101);
    check_frame(24'h00bfbf);
    fork
      check_frame(24'h006666);
      begin set_brightness(40); check_pwm(40, 3'b101); end
    join
    fork
      check_frame(24'h000000);
      begin set_brightness(0); check_pwm(0, 3'b101); end
    join
    fork
      check_frame(24'h00ffff);
      begin set_brightness(100); check_pwm(100, 3'b101); end
    join
    fork
      check_frame(24'hff0000);
      begin set_color(3'b010); check_pwm(100, 3'b010); end
    join
    fork
      check_frame(24'h800000);
      begin set_brightness(50); check_pwm(50, 3'b010); end
    join
    fork
      check_frame(24'h660000);
      begin
        set_brightness(40);
        @(posedge new_red);
        set_brightness(20);
        set_brightness(100);
      end
    join
    check_frame(24'hff0000);
    check_pwm(100, 3'b010);
    fork
      check_frame(24'h004d4d);
      begin
        @(negedge clk);
        color = 3'b101;
        brightness = 30;
        update = 1;
        brightness_update = 1;
        @(negedge clk);
        update = 0;
        brightness_update = 0;
        check_pwm(30, 3'b101);
      end
    join
    for (level = 0; level <= 100; level = level + 1) begin
      set_brightness(level);
      check_pwm(level, 3'b101);
      if (new_board.ws_brightness !== ((level * 255 + 50) / 100))
        $fatal(1, "WS2812B scaling mismatch at %0d%%", level);
    end
    $display("Runtime LED brightness tests passed");
    $finish;
  end

  initial begin
    #5000000;
    $fatal(1, "test timed out");
  end
endmodule
