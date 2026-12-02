cmake_minimum_required(VERSION 3.22.1)
project(village_runtime C)

add_library(village_runtime SHARED nso_inspect.c)
