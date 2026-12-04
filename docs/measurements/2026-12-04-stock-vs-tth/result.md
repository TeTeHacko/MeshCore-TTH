## Zero (DUT disconnected)

| meter | Z1 | Z2 | I0 used | residual offset u |
|---|---|---|---|---|
| cb-fbfe18 | -0.1190 mA | -0.1158 mA | -0.1174 mA | 0.0009 mA |
| cb-4faa24 | +0.1137 mA | +0.1174 mA | +0.1156 mA | 0.0011 mA |

## Cells

| cell | meter | bus V | samples | 1-min blocks | I | u_A (SEM) | u_c | U (k=2) |
|---|---|---|---|---|---|---|---|---|
| A1 | cb-fbfe18 | 3.261 | 476578 | 10 | 6.865 mA | 0.0004 | 0.040 | ±0.080 mA |
| A1 | cb-4faa24 | 3.256 | 448672 | 10 | 6.874 mA | 0.0003 | 0.040 | ±0.080 mA |
| S2 | cb-fbfe18 | 3.259 | 478962 | 10 | 7.273 mA | 0.0030 | 0.042 | ±0.085 mA |
| S2 | cb-4faa24 | 3.255 | 453442 | 10 | 7.259 mA | 0.0015 | 0.042 | ±0.084 mA |
| S1 | cb-fbfe18 | 3.250 | 477325 | 10 | 10.121 mA | 0.0003 | 0.059 | ±0.118 mA |
| S1 | cb-4faa24 | 3.244 | 452826 | 10 | 10.131 mA | 0.0004 | 0.059 | ±0.118 mA |
| A2 | cb-fbfe18 | 3.259 | 467584 | 11 | 6.867 mA | 0.0002 | 0.040 | ±0.080 mA |
| A2 | cb-4faa24 | 3.254 | 446689 | 11 | 6.878 mA | 0.0006 | 0.040 | ±0.080 mA |
| C | cb-fbfe18 | 3.258 | 475598 | 10 | 7.353 mA | 0.0007 | 0.043 | ±0.085 mA |
| C | cb-4faa24 | 3.252 | 453178 | 10 | 7.349 mA | 0.0008 | 0.043 | ±0.085 mA |
| C2 | cb-fbfe18 | 3.264 | 475480 | 10 | 5.452 mA | 0.0807 | 0.087 | ±0.173 mA |
| C2 | cb-4faa24 | 3.261 | 447372 | 10 | 5.451 mA | 0.0806 | 0.087 | ±0.173 mA |

## Repeatability A1 vs A2

- cb-fbfe18: |A1 - A2| = 2.5 uA, u_rep = 1.8 uA
- cb-4faa24: |A1 - A2| = 3.4 uA, u_rep = 2.4 uA

## Agreement of the two meters (E_n = |I1 - I2| / sqrt(U1^2 + U2^2), <= 1 agrees)

| cell | cb-fbfe18 | cb-4faa24 | difference | E_n |
|---|---|---|---|---|
| A1 | 6.865 | 6.874 | 0.009 mA | 0.08 |
| S2 | 7.273 | 7.259 | 0.014 mA | 0.11 |
| S1 | 10.121 | 10.131 | 0.009 mA | 0.06 |
| A2 | 6.867 | 6.878 | 0.010 mA | 0.09 |
| C | 7.353 | 7.349 | 0.005 mA | 0.04 |
| C2 | 5.452 | 5.451 | 0.002 mA | 0.01 |

## Result (mean of both meters; differences against A = mean of A1 and A2)

| configuration | I | U (k=2) | vs tth | relative |
|---|---|---|---|---|
| tth release, powersaving on | 6.869 mA | ±0.080 | -0.001 ± 0.006 mA |  |
| tth release, again | 6.872 mA | ±0.080 | +0.001 ± 0.006 mA |  |
| stock v1.19.0 + powersaving on | 7.266 mA | ±0.085 | +0.395 ± 0.010 mA | +5.4 % of this |
| stock v1.19.0 as shipped (powersaving off) | 10.126 mA | ±0.118 | +3.255 ± 0.038 mA | +32.1 % of this |
| MeshCore Czech v1.19.0.01, powersaving on, rxps off | 7.351 mA | ±0.085 | +0.480 ± 0.008 mA | +6.5 % of this |
| MeshCore Czech, its default rxps balanced, powersaving on | 5.452 mA | ±0.173 | -1.419 ± 0.229 mA | -26.0 % of this |
