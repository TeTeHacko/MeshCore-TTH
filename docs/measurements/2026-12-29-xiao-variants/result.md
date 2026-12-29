cell                   board      mA    SEM  U(k=2)  min dropped
c1-x4on-x8comp         x4      6.382  0.005   0.075   10       0
c1-x4on-x8comp         x8      7.589  0.032   0.181   10       0
c2-x4off-x8comp        x4     10.004  0.004   0.116   10       0
c2-x4off-x8comp        x8      7.616  0.028   0.178   10       0
d1-x4on-x8off          x4      6.379  0.005   0.075   10       0
d1-x4on-x8off          x8     10.206  0.009   0.188   10       0
d2-x4off-x8on          x4     10.027  0.004   0.117   10       0
d2-x4off-x8on          x8      6.691  0.009   0.165   10       0
d3-x4off-x8on          x4     10.022  0.005   0.117   10       0
d3-x4off-x8on          x8      6.678  0.014   0.166   10       0
d4-x4on-x8off          x4      6.377  0.004   0.074   10       0
d4-x4on-x8off          x8     10.202  0.006   0.187   10       0
e0-led-R0              x4      6.383  0.004   0.074   10       0
e0-led-R0              x8      6.671  0.009   0.165   10       0
e1-led-R1              x4      6.384  0.005   0.075   10       0
e1-led-R1              x8      6.716  0.017   0.167   10       0
e2-led-R0              x4      6.381  0.005   0.075   10       0
e2-led-R0              x8      6.667  0.011   0.165   10       0
e3-led-R1              x4      6.377  0.004   0.075   10       0
e3-led-R1              x8      6.741  0.021   0.169   10       0
f1-x4R0-x8C0           x4      6.382  0.006   0.075   10       0
f1-x4R0-x8C0           x8      7.577  0.029   0.179   10       0
f2-x4R0n-x8R0          x4      6.396  0.004   0.075   10       0
f2-x4R0n-x8R0          x8      6.663  0.014   0.166   10       0
f3-x4R0-x8C0           x4      6.397  0.003   0.075   10       0
f3-x4R0-x8C0           x8      7.590  0.046   0.192   10       0
f4-x4R0n-x8R0          x4      6.398  0.004   0.075   10       0
f4-x4R0n-x8R0          x8      6.668  0.012   0.166   10       0

board condition        cells  mean mA  spread
x4    R0 ps off            3   10.017   0.023
x4    R0 ps on             9    6.383   0.020
x4    R0n ps on            2    6.397   0.001
x8    C-old                2    7.603   0.027
x8    C0                   2    7.583   0.013
x8    R0 ps off            2   10.204   0.004
x8    R0 ps on             6    6.673   0.028
x8    R1 ps on (LED)       2    6.729   0.025
x4: a difference of two-cell means counts above 0.016 mA (2 s, 3 repeated conditions)
x8: a difference of two-cell means counts above 0.026 mA (2 s, 5 repeated conditions)

comparison (B - A)
x4 R0 ps off        -> R0 ps on          -3.635 mA
x8 R0 ps off        -> R0 ps on          -3.531 mA
x8 R0 ps on         -> R1 ps on (LED)    +0.056 mA
x4 R0n ps on        -> R0 ps on          -0.014 mA  (below threshold)
x8 R0 ps on         -> C0                +0.910 mA
x8 C-old            -> C0                -0.019 mA  (below threshold)
x8 - x4 at R0 ps on: +0.290 mA
x8 - x4 at R0 ps off: +0.187 mA

poweroff of x4 (raw = without the zero correction)
a4-zero  raw   0.168 mA  SEM  0.003  min 4
a4-on    raw   6.550 mA  SEM  0.011  min 3
a4-off   raw   0.184 mA  SEM  0.001  min 5
off - zero: +0.016 mA; on - zero: +6.382 mA

 dBm freq     SF    B total mA   peak over idle  mC/pkt ms (mC/mA)  airtime 3V3 min pkts
  -9 866.5     8   20     17.6   18.0      10.5    3.15        300      304   3.276    4
  -9 866.5     8  180     17.6   18.3      10.5   11.65       1109     1123   3.279    4
   0 866.5     8   20     23.5   24.3      16.4    5.01        306      304   3.275    4
   0 866.5     8  180     23.5   24.1      16.4   18.34       1120     1123   3.275    4
   7 866.5     8   20     36.1   36.5      29.0    8.85        305      304   3.271    4
   7 866.5     8  180     36.2   37.0      29.1   32.65       1121     1123   3.270    4
  14 866.5     8   20     58.8   59.5      51.7   15.75        304      304   3.260    4
  14 866.5     8  180     59.1   59.8      52.0   58.16       1118     1123   3.258    4
  17 869.525   7   20     72.1   73.0      65.1   10.65        164      162   3.258    4
  17 869.525   7  180     72.3   73.0      65.2   41.24        632      633   3.212    4
  20 869.525   7   20     82.7   84.6      75.8   12.46        165      162   3.251    4
  20 869.525   7  180     84.6   85.3      77.6   49.10        633      633   3.244    4
  22 869.525   7   20     85.7   94.1      78.8   14.03        178      162   3.246    4
  22 869.525   7  180     93.0   93.6      85.9   54.23        631      633   3.244    4
