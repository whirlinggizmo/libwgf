# ecs-arcade3d, built against a staged libwgf (../wgf_example.cmake).
cmake_minimum_required(VERSION 3.21)
project(ecs_arcade3d LANGUAGES C)
include(../wgf_example.cmake)
wgf_example(ecs-arcade3d main.c)
