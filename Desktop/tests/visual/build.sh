#!/bin/zsh
# Build the recorder and the virtual pointer into $1.
set -e
here=${0:A:h}
mkdir -p $1
xcrun swiftc -swift-version 5 -parse-as-library -O $here/recorder.swift -o $1/recorder &
swift=$!
xcrun clang -dynamiclib -fobjc-arc -O1 -Wall $here/pointer.m -framework AppKit -framework QuartzCore -o $1/pointer.dylib
wait $swift
