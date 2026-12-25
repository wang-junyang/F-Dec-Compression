# Ryū source

Source: https://github.com/ulfjack/ryu, commit `4c0618b0e44f7ef027ebae05d2cc7812048f7c8f`.
The C source and default full tables are kept unchanged. The licenses are
`LICENSE-Apache2` and `LICENSE-Boost`.

The study adapter includes `ryu/d2s.c` and calls `d2d_small_int` or `d2d`
to obtain the shortest decimal coefficient and exponent. It does not call
the public string-formatting entry points. The upstream source still contains
those entry points; they are not a test configuration.
