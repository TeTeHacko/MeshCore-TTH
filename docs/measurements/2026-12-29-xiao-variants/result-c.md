C1 cells
cell board rxps     pre sent recv     mA median  vs off
g1   x4    off       32   35   35   6.34   6.33 
g2   x4    balanced  32   35   35   4.66   4.51   -1.67
g3   x4    off       32   35   35   6.32   6.33 
g4   x4    max       32   35   35   4.39   4.07   -1.94
g5   x4    off       16   35   35   6.34   6.34 
g6   x4    balanced  16   35   35   4.73   4.57   -1.60
g1   x8    balanced  32   35   35   4.76   4.70   -1.78
g2   x8    off       32   35   35   6.52   6.47 
g3   x8    max       32   35   35   4.26   4.14   -2.28
g4   x8    off       32   35   35   6.55   6.48 
g5   x8    balanced  16   35   35   4.72   4.68   -1.82
g6   x8    off       16   35   35   6.55   6.51 

off cells of a board: x4 6.33 mA (spread 0.02), x8 6.54 mA (spread 0.03)

saving against off, same board (mean of the cell; in brackets by its median minute)
x4 balanced -1.64 mA (-1.80), -26 %, 2 cells
x4 max      -1.94 mA (-2.27), -31 %, 1 cells
x8 balanced -1.80 mA (-1.80), -28 %, 2 cells
x8 max      -2.28 mA (-2.35), -35 %, 1 cells

losses, C1
board rxps     pre sent lost 95 % upper
x4    off       32   70    0       4.2 %
x4    off       16   35    0       8.2 %
x4    balanced  32   35    0       8.2 %
x4    balanced  16   35    0       8.2 %
x4    max       32   35    0       8.2 %
x8    off       32   70    0       4.2 %
x8    off       16   35    0       8.2 %
x8    balanced  32   35    0       8.2 %
x8    balanced  16   35    0       8.2 %
x8    max       32   35    0       8.2 %
both  off       32  140    0       2.1 %
both  off       16   70    0       4.2 %
both  balanced  32   70    0       4.2 %
both  balanced  16   70    0       4.2 %
both  max       32   70    0       4.2 %

C2 00:00 - 09:02, 19 counter snapshots
sent (transmitter counters): x6 756, x4 108, x8 108
received:                    x6 216, x4 864, x8 864
snapshots where a receiver's count differs from what the two others sent: 0 []
x6 -> x4, x6 -> x8 (each)    0 lost of 756: 95 % upper 0.40 %
x4 <-> x8 and to x6 (each)   0 lost of 108: 95 % upper 2.74 %
recv_errors, tx_start_fail, tx_timeout (all snapshots, all nodes): [(0, 0, 0)]
rxps effective, err, fail (x4, x8): [('-', '-', '-'), ('armed', '0', '0')]
x4: uptime 10773 -> 43009 s, went back 0 times; boot time implied 21:06-21:07; RESETREAS ['0x00000004']
x8: uptime 19974 -> 52184 s, went back 0 times; boot time implied 18:33-18:33; RESETREAS ['0x00000004']
noise floor x4: median -108 dBm, -109 to -101
noise floor x8: median -106 dBm, -106 to -105
noise floor x6: median -109 dBm, -109 to -107

C2 current (both boards rxps balanced, powersaving on)
from   x4 mA  x8 mA temp C
00:00   4.69   4.80   32.9
01:00   4.64   4.77   33.0
02:00   4.65   4.76   31.7
03:00   4.68   4.77   30.2
04:00   4.73   4.73   29.5
05:00   4.66   4.76   29.1
06:00   4.63   4.78   28.8
07:00   4.65   4.79   28.4
08:00   4.66   4.76   28.2
x4: whole run 4.67 mA, median minute 4.50 mA
x8: whole run 4.77 mA, median minute 4.68 mA

x4 blocks above 5.8 mA lasting 10 s or more: 57, 6.4 % of the run, 10-62 s
x8 mean during them 4.73 mA, otherwise 4.77 mA
