# gfx-lit-particles, built against a staged libwgf (../wgf_example.cmake).
cmake_minimum_required(VERSION 3.21)
project(gfx_lit_particles LANGUAGES C)
include(../wgf_example.cmake)
wgf_example(gfx-lit-particles ASSETS main.c)
