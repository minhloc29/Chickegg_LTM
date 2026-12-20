CC        ?= gcc
CFLAGS    ?= -O2
MANDATORY  = -std=c11 -Wall -Wextra -D_GNU_SOURCE -I.
ALL_CFLAGS = $(CFLAGS) $(MANDATORY)

BIN = farm_sim controller

SIM_OBJ = common/net.o sim/main.o sim/device.o sim/handler.o
CLI_OBJ = common/net.o client/main.o client/store.o client/remote.o

all: $(BIN)

farm_sim: $(SIM_OBJ)
	$(CC) $(ALL_CFLAGS) -o $@ $(SIM_OBJ)

controller: $(CLI_OBJ)
	$(CC) $(ALL_CFLAGS) -o $@ $(CLI_OBJ)

.c.o:
	$(CC) $(ALL_CFLAGS) -c $< -o $@

common/net.o: common/net.c common/net.h common/proto.h
sim/main.o:  sim/main.c  sim/device.h sim/handler.h common/net.h common/proto.h
sim/device.o: sim/device.c sim/device.h common/net.h common/proto.h
sim/handler.o: sim/handler.c sim/handler.h sim/device.h common/net.h common/proto.h
client/main.o:  client/main.c  client/store.h client/remote.h
client/store.o: client/store.c client/store.h common/net.h common/proto.h
client/remote.o: client/remote.c client/remote.h common/net.h common/proto.h

test: all
	python3 -I tests/e2e.py
	python3 -I tests/sim_edge.py
	python3 -I tests/client_flow.py

UNIT_SRC = tests/unit/test_main.c tests/unit/test_net.c tests/unit/test_device.c \
           tests/unit/test_handler.c tests/unit/test_store.c tests/unit/test_remote.c
MOD_SRC  = common/net.c sim/device.c sim/handler.c client/store.c client/remote.c

unit:
	$(CC) -O0 -g $(MANDATORY) -o tests/unit/run_unit $(UNIT_SRC) $(MOD_SRC)
	./tests/unit/run_unit

coverage:
	sh tests/coverage.sh

load: all
	python3 -I tests/load.py

asan: clean
	$(MAKE) CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"

clean:
	rm -f $(BIN) common/*.o sim/*.o client/*.o tests/unit/run_unit
	rm -rf build/cov

.PHONY: all test unit coverage load asan clean
