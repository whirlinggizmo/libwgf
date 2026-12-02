# physics2d-platformer, built against a staged libwgf (../wgf_example.cmake).
cmake_minimum_required(VERSION 3.21)
project(physics2d_platformer LANGUAGES C)
include(../wgf_example.cmake)
wgf_example(physics2d-platformer main.c)
