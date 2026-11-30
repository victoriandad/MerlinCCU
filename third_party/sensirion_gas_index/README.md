# Sensirion Gas Index Algorithm

`sensirion_gas_index_algorithm.c` and `.h` are Sensirion's VOC and NOx
Index algorithm, release 3.2.2 of
<https://github.com/Sensirion/gas-index-algorithm>, unmodified. Its licence
is the BSD 3-Clause licence in `LICENSE`.

The firmware feeds it the SGP40's raw signal every 10 seconds
(`environment_sensor_manager.cpp`) and shows the VOC Index it returns as an
air-quality band (#157). Sensirion tested the algorithm at 1 s and 10 s
sampling intervals; a `static_assert` there keeps the interval at 10 s.

To update, replace the two source files and `LICENSE` with a newer release.
