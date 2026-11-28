// Timing is based on the 84 MHz system clock.
module ws2812b(
  input clk,
  input update,
  input [7:0] red,
  input [7:0] green,
  input [7:0] blue,
  output reg data_out = 1'b0
);

localparam RESET = 2'd0, IDLE = 2'd1, SEND = 2'd2;
localparam RESET_CYCLES = 25200; // 300 us, including WS2812B-V6
localparam BIT_CYCLES = 105;   // 1.25 us
localparam T0H_CYCLES = 30;
localparam T1H_CYCLES = 60;

reg [1:0] state = RESET;
reg [14:0] reset_count = 0;
reg [6:0] bit_cycle = 0;
reg [4:0] bit_count = 0;
reg [23:0] shift = 0;
reg [23:0] pending_color = 0;
reg pending = 1'b0;

always @(posedge clk) begin
  if (update) begin
    pending_color <= {green, red, blue};
    pending <= 1'b1;
  end

  case (state)
    RESET: begin
      if (reset_count == RESET_CYCLES - 1) begin
        reset_count <= 0;
        state <= IDLE;
      end else
        reset_count <= reset_count + 1'b1;
    end
    IDLE: begin
      if (pending) begin
        shift <= pending_color;
        bit_count <= 0;
        bit_cycle <= 0;
        pending <= update;
        data_out <= 1'b1;
        state <= SEND;
      end
    end
    SEND: begin
      if (bit_cycle == BIT_CYCLES - 1) begin
        bit_cycle <= 0;
        shift <= {shift[22:0], 1'b0};
        if (bit_count == 23) begin
          data_out <= 1'b0;
          state <= RESET;
        end else begin
          bit_count <= bit_count + 1'b1;
          data_out <= 1'b1;
        end
      end else begin
        bit_cycle <= bit_cycle + 1'b1;
        if (bit_cycle == (shift[23] ? T1H_CYCLES : T0H_CYCLES) - 1)
          data_out <= 1'b0;
      end
    end
    default: begin
      data_out <= 1'b0;
      reset_count <= 0;
      state <= RESET;
    end
  endcase
end

endmodule
