# The 2D physics benchmark, built against a staged libwgf (examples/c/wgf_example.cmake) by
# tools/bench/measure_physics2d.py.
cmake_minimum_required(VERSION 3.21)
project(bench_physics2d LANGUAGES C)
include(../../../examples/c/wgf_example.cmake)
wgf_example(bench_physics2d main.c)
