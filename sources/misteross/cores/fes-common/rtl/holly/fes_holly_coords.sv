package fes_holly_coords;
    // Values above the output range return an overflow sentinel. Truncate
    // finite fractions toward zero. The source significand is at most 24 bits.
    function automatic logic [24:0] magnitude(input logic [30:0] bits, input logic [7:0] bias);
        logic [8:0] exponent;
        logic [4:0] shift;
        exponent = {1'b0, bits[30:23]} + {1'b0, bias};
        shift = 5'(150 - exponent);
        if (exponent < 127)
            return 0;
        if (exponent > 150)
            return 25'h100_0000;
        return {1'b0, (24'h80_0000 | {1'b0, bits[22:0]})} >> shift;
    endfunction

    function automatic logic signed [25:0] scaled(input logic [31:0] bits, input logic [7:0] bias);
        logic signed [25:0] value;
        value = $signed({1'b0, magnitude(bits[30:0], bias)});
        return bits[31] ? -value : value;
    endfunction

    // Quantize screen positions to the nearest 1/4096 pixel.
    function automatic logic signed [23:0] screen_fixed(input logic [31:0] bits);
        logic [24:0] twice_magnitude;
        logic signed [23:0] rounded;
        twice_magnitude = magnitude(bits[30:0], 13);
        rounded = 24'((twice_magnitude + 1'b1) >> 1);
        return bits[31] ? -rounded : rounded;
    endfunction

    function automatic logic signed [17:0] uv_fixed(input logic [31:0] bits);
        logic signed [25:0] value;
        value = scaled(bits, 14);
        if (value > 26'sd131071)
            return 18'sd131071;
        if (value < -26'sd131072)
            return -18'sd131072;
        return value[17:0];
    endfunction

endpackage
