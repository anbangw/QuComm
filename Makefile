CXX ?= c++
BUILD ?= build
ANGLE_BITS ?= 128
QUCOMM_JOBS ?= 3
QUCOMM_OUTPUT ?= $(BUILD)/qucomm_examples
CXXFLAGS ?= -O3 -DNDEBUG
CPPFLAGS += -Iinclude -iquote src -DDQC_ANGLE_BITS=$(ANGLE_BITS)
ifeq ($(ANGLE_BITS),128)
LDLIBS += -lquadmath
endif
FLAGS = -std=c++20 -Wall -Wextra -Wpedantic -pthread -MMD -MP
# Discover implementation files recursively and preserve their module paths in build/.
cpp_sources = $(wildcard $(1)*.cpp) $(foreach dir,$(wildcard $(1)*/),$(call cpp_sources,$(dir)))
LIBSRC := $(sort $(call cpp_sources,src/))
LIBOBJ = $(patsubst src/%.cpp,$(BUILD)/src/%.o,$(LIBSRC))
EXAMPLEOBJ = $(BUILD)/examples/qucomm_examples.o $(BUILD)/examples/benchmarks.o
all: $(BUILD)/qucomm_examples_runner
$(BUILD)/libdqc.a: $(LIBOBJ)
	$(AR) rcs $@ $^
$(BUILD)/qucomm_examples_runner: $(EXAMPLEOBJ) $(BUILD)/libdqc.a
	$(CXX) $(CXXFLAGS) -pthread $^ $(LDFLAGS) $(LDLIBS) -o $@
$(BUILD)/.angle-bits: FORCE
	@mkdir -p $(@D)
	@if [ ! -f $@ ] || [ "$$(cat $@)" != "$(ANGLE_BITS)" ]; then printf '%s\n' '$(ANGLE_BITS)' > $@; fi
$(BUILD)/%.o: %.cpp $(BUILD)/.angle-bits
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(FLAGS) -c $< -o $@
qucomm_examples: $(BUILD)/qucomm_examples_runner
	$(BUILD)/qucomm_examples_runner --jobs $(QUCOMM_JOBS) --output "$(QUCOMM_OUTPUT)"
-include $(LIBOBJ:.o=.d) $(EXAMPLEOBJ:.o=.d)
.PHONY: all qucomm_examples FORCE
