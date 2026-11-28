`timescale 1ns/1ps

module Gowin_rPLL(output clkout, input clkin);
  assign clkout = clkin;
endmodule

module led_spi_tb;
  reg clk = 0;
  always #5.952 clk = ~clk;
  reg cs = 1, sck = 0, mosi = 0;
  wire red, green, blue;
  wire [3:0] board_leds;
  pulldown (green);
  pulldown (blue);

  top dut(.clk_in(clk), .CS_FPGA(cs), .SCK(sck), .MOSI(mosi),
          .CONF(4'b0), .LED(board_leds),
          .LED_RED(red), .LED_GREEN(green), .LED_BLUE(blue),
          .FLASH_SPI_SO(1'b1));

  task send_byte(input [7:0] data);
    integer i;
    begin
      for (i = 7; i >= 0; i = i - 1) begin
        mosi = data[i];
        #120;
        sck = 1;
        #120;
        sck = 0;
      end
    end
  endtask

  task command(input [7:0] opcode, input [7:0] data);
    begin
      cs = 0;
      #120;
      send_byte(opcode);
      send_byte(data);
      #120;
      cs = 1;
      #200;
    end
  endtask

  task check_red_pwm(input integer duty);
    integer i, count;
    begin
      count = 0;
      for (i = 0; i < 100; i = i + 1) begin
        @(negedge clk);
        if (red !== 1'b0 && red !== 1'b1)
          $fatal(1, "unknown red output");
        count = count + red;
      end
      if (count != duty)
        $fatal(1, "red PWM %0d, expected %0d", count, duty);
    end
  endtask

  task check_activity_pwm(input integer duty);
    integer i, count;
    begin
      count = 0;
      for (i = 0; i < 100; i = i + 1) begin
        @(negedge clk);
        if (dut.activity_led[3] !== 1'b1)
          $fatal(1, "activity LED source unexpectedly low");
        count = count + board_leds[3];
      end
      if (count != duty)
        $fatal(1, "activity LED PWM %0d, expected %0d", count, duty);
    end
  endtask

  initial begin
    #14000;
    command(26, 1);
    command(35, 40);
    if (dut.spi_error !== 0)
      $fatal(1, "valid brightness command rejected");
    check_red_pwm(40);
    command(35, 101);
    if (dut.spi_error !== 1 || dut.leds.brightness_value !== 40 ||
        dut.activity_led[3] !== 1'b1)
      $fatal(1, "invalid brightness was not rejected and reported");
    check_red_pwm(40);
    check_activity_pwm(40);
    command(35, 0);
    check_red_pwm(0);
    command(35, 100);
    check_red_pwm(100);
    check_activity_pwm(100);
    $display("SPI brightness command tests passed");
    $finish;
  end
endmodule
