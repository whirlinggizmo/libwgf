# ecs-scene-file, built against a staged libwgf (../wgf_example.cmake).
cmake_minimum_required(VERSION 3.21)
project(ecs_scene_file LANGUAGES C)
include(../wgf_example.cmake)
wgf_example(ecs-scene-file ASSETS main.c)
