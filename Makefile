# Native Linux development build (not a release package).
CC ?= cc
CFLAGS ?= -O2 -g
BUILD := build/linux
CPPFLAGS += -D_GNU_SOURCE -DAMI_LIB_GATE_BUILD_FLAVOR_DEBUG -I$(BUILD)/include -Iinclude -Ithird_party/musashi
SRC := $(filter-out src/memwatch.c src/flows/flow_helper_stdio.c src/flows/flow_parallel_utils.c,\
         $(wildcard src/*.c src/68k/*.c src/bridges/*.c src/flows/*.c)) \
       third_party/musashi/m68kcpu.c third_party/musashi/m68kops.c \
       third_party/musashi/m68kdasm.c third_party/musashi/softfloat/softfloat.c
OBJ := $(SRC:%.c=$(BUILD)/%.o)
CORE := $(filter-out $(BUILD)/src/flows/main.o,$(OBJ))
CLI := $(BUILD)/ami-lib-gate
UNITS := $(addprefix $(BUILD)/tests_unit/,test_bridge_stack test_runtime_memory)

.PHONY: all check clean
all: $(CLI)
$(CLI): $(OBJ) | $(BUILD)/assigns.ini
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -lm -o $@
$(BUILD)/assigns.ini: assigns.ini
	@mkdir -p $(@D)
	cp $< $@
$(BUILD)/include/lvo.h: resources/LVOs.i scripts/generate_lvo_header.py
	python3 scripts/generate_lvo_header.py --input $< --output $@
$(BUILD)/src/bridges/lvo_registry.o: $(BUILD)/include/lvo.h
$(BUILD)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Werror=implicit-function-declaration -MMD -MP -c $< -o $@
$(BUILD)/tests_unit/test_bridge_stack: $(BUILD)/tests_unit/test_bridge_stack.o $(BUILD)/src/bridges/bridge_stack_utils.o
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(BUILD)/tests_unit/test_runtime_memory: $(BUILD)/tests_unit/test_runtime_memory.o $(CORE)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -lm -o $@
check: $(CLI) $(UNITS)
	$(BUILD)/tests_unit/test_bridge_stack
	$(BUILD)/tests_unit/test_runtime_memory
	sh scripts/test-linux-cli.sh $(CLI)
clean:
	rm -rf $(BUILD)
-include $(OBJ:.o=.d) $(addsuffix .d,$(UNITS))
