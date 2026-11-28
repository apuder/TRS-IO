module led_controller #(
  parameter [7:0] BRIGHTNESS = 8'd75 // initial percentage, 0 to 100
)(
  input clk,
  input update,
  input brightness_update,
  input [7:0] brightness,
  input red,
  input green,
  input blue,
  output pwm_on, // brightness-gated PWM signal for activity LEDs
  output led_red,
  inout led_green,
  inout led_blue
);

// The pin constraints provide weak pull-downs during detection. The v1.2
// board overrides them with 4.7k pull-ups; the original v1.1 board does not.
reg [9:0] detect_count = 0;
reg detected = 1'b0;
reg is_ws2812b = 1'b0;
reg [1:0] green_sync = 0;
reg [1:0] blue_sync = 0;
reg [2:0] color = 0;
reg [6:0] pwm_count = 0;
reg [7:0] brightness_value = BRIGHTNESS;
assign pwm_on = {1'b0, pwm_count} < brightness_value;
wire [7:0] next_brightness = brightness_update ? brightness : brightness_value;
wire [2:0] next_color = update ? {blue, green, red} : color;
// Round percentage to the nearest 8-bit WS2812B intensity.
wire [15:0] brightness_scaled = (next_brightness * 16'd255 + 16'd50) / 16'd100;
wire [7:0] ws_brightness = brightness_scaled[7:0];
wire ws_data;

always @(posedge clk) begin
  pwm_count <= pwm_count == 99 ? 0 : pwm_count + 1'b1;
  green_sync <= {green_sync[0], led_green};
  blue_sync <= {blue_sync[0], led_blue};

  if (!detected) begin
    detect_count <= detect_count + 1'b1;
    if (&detect_count) begin
      is_ws2812b <= green_sync[1] && blue_sync[1];
      detected <= 1'b1;
    end
  end

  if (update)
    color <= {blue, green, red};
  if (brightness_update)
    brightness_value <= brightness;
end

ws2812b led_driver(
  .clk(clk),
  .update(update || brightness_update),
  .red(next_color[0] ? ws_brightness : 8'd0),
  .green(next_color[1] ? ws_brightness : 8'd0),
  .blue(next_color[2] ? ws_brightness : 8'd0),
  .data_out(ws_data)
);

assign led_red = detected ? (is_ws2812b ? ws_data : color[0] && pwm_on) : 1'b0;
assign led_green = detected && !is_ws2812b ? color[1] && pwm_on : 1'bz;
assign led_blue = detected && !is_ws2812b ? color[2] && pwm_on : 1'bz;

endmodule
