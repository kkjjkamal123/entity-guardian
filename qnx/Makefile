# QNX SDP 8.0. First: source ~/qnx800/qnxsdp-env.sh
#   make                -> build/aarch64le/{guardian,sdv_task,loadgen}  (Raspberry Pi 5)
#   make ARCH=x86_64    -> QEMU x86_64 target
#   make host-test      -> unit tests of the pure logic with the host compiler
ARCH   ?= aarch64le
CC     := qcc -Vgcc_nto$(ARCH)
CFLAGS := -O2 -Wall -std=gnu11 -I../common -Iguardian
OUT    := build/$(ARCH)

all: $(OUT)/guardian $(OUT)/sdv_task $(OUT)/loadgen

$(OUT)/guardian: guardian/main.c guardian/resmgr.c guardian/uart.c guardian/predictor.c guardian/policy.c ../common/frame.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $^ -lm

$(OUT)/sdv_task: tasks/sdv_task.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $^

$(OUT)/loadgen: loadgen/loadgen.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $^

$(OUT) build:
	mkdir -p $@

host-test: test/test_logic.c guardian/predictor.c guardian/policy.c ../common/frame.c | build
	cc -O1 -Wall -Wextra -std=c11 -I../common -Iguardian -o build/test_logic $^ -lm
	./build/test_logic

clean:
	rm -rf build

.PHONY: all host-test clean
