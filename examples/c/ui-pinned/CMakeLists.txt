# ui-pinned, built against a staged libwgf (../wgf_example.cmake).
cmake_minimum_required(VERSION 3.21)
project(ui_pinned LANGUAGES C)
include(../wgf_example.cmake)
wgf_example(ui-pinned ASSETS main.c)
