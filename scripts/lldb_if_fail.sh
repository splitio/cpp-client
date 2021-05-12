#!/bin/sh

ulimit -c unlimited && ("$@" || (lldb -c `ls -t /cores/* | head -n1` \
  --batch -o 'thread backtrace all' -o 'quit' && exit 1))
