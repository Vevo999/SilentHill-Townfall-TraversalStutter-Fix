#!/bin/sh
x86_64-w64-mingw32-g++ -O2 -std=c++17 -Wall $EXTRA -shared main.cpp dsound.def -o ${1:-dsound.dll} -static -static-libgcc -static-libstdc++ -s -ladvapi32 -luser32
