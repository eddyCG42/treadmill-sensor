CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra

test: test_vo2_core
	./test_vo2_core

test_vo2_core: test_vo2_core.cpp ../firmware/vo2_mask/vo2_core.cpp ../firmware/vo2_mask/vo2_core.h
	$(CXX) $(CXXFLAGS) -o $@ test_vo2_core.cpp ../firmware/vo2_mask/vo2_core.cpp -lm

clean:
	rm -f test_vo2_core

.PHONY: test clean

# Compile-check the whole sketch against mock Arduino headers (no ESP32 toolchain needed).
SKETCH = ../firmware/vo2_mask
mockcheck:
	cp $(SKETCH)/vo2_mask.ino /tmp/vo2_mask_ino.cpp
	$(CXX) -std=gnu++17 -Wall -Wextra -Wno-unused-parameter -Imock -I$(SKETCH) -o /tmp/vo2_mock \
	  /tmp/vo2_mask_ino.cpp $(SKETCH)/sensors.cpp $(SKETCH)/settings.cpp $(SKETCH)/logstore.cpp \
	  $(SKETCH)/net.cpp $(SKETCH)/vo2_core.cpp mock/mock.cpp -lm
	/tmp/vo2_mock | head -5

.PHONY: mockcheck
