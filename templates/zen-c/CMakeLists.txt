# @NAME@, a program on libwgf in Zen C, built against the libwgf `wgf new` made it from
# (WGF_ROOT): its cmake/wgf_app.cmake says how, and what can be set.
cmake_minimum_required(VERSION 3.21)
project(@NAME@ LANGUAGES C)
set(WGF_ROOT "@WGF_ROOT@" CACHE PATH "The libwgf this program builds against")
include("${WGF_ROOT}/cmake/wgf_app.cmake")
wgf_app(@NAME@ SOURCES src/main.zc ASSETS assets)
