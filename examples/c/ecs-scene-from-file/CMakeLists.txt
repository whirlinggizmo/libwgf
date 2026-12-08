# ecs-scene-from-file, built against a staged libwgf (../wgf_example.cmake).
cmake_minimum_required(VERSION 3.21)
project(ecs_scene_from_file LANGUAGES C)
include(../wgf_example.cmake)
wgf_example(ecs-scene-from-file ASSETS main.c)
