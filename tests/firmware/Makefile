# Host unit tests. Built as C++11 to match the device core (gnu++11).
CXX ?= c++
CXXFLAGS ?= -std=c++11 -Wall -Wextra -Werror -O1
SRC := ../../firmware/FootPedal/src
LIB_SRCS := $(SRC)/output/input_state.cpp $(SRC)/actions/mapping_engine.cpp \
            $(SRC)/config/config_defaults.cpp $(SRC)/config/config_validation.cpp \
            $(SRC)/output/output_manager.cpp $(SRC)/transports/connection_manager.cpp \
            $(SRC)/storage/config_codec.cpp $(SRC)/storage/config_store.cpp \
            $(SRC)/protocol/frame.cpp $(SRC)/protocol/config_protocol.cpp $(SRC)/protocol/serial_channel.cpp $(SRC)/transports/pairing_policy.cpp $(SRC)/transports/gatt_peers.cpp \
            $(SRC)/power/power_policy.cpp
HDRS := $(shell find $(SRC) -name '*.h')

.PHONY: test clean
test: bin/test_debouncer bin/test_mapping bin/test_output bin/test_connection bin/test_storage bin/test_protocol bin/test_pairing bin/test_gatt_peers bin/test_power
	./bin/test_debouncer
	./bin/test_mapping
	./bin/test_output
	./bin/test_connection
	./bin/test_storage
	./bin/test_protocol
	./bin/test_pairing
	./bin/test_gatt_peers
	./bin/test_power

bin/test_debouncer: test_debouncer.cpp $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_debouncer.cpp

bin/test_mapping: test_mapping.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_mapping.cpp $(LIB_SRCS)

bin/test_output: test_output.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_output.cpp $(LIB_SRCS)

bin/test_connection: test_connection.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_connection.cpp $(LIB_SRCS)

bin/test_storage: test_storage.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_storage.cpp $(LIB_SRCS)

bin/test_protocol: test_protocol.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_protocol.cpp $(LIB_SRCS)

bin/test_pairing: test_pairing.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_pairing.cpp $(LIB_SRCS)

bin/test_gatt_peers: test_gatt_peers.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_gatt_peers.cpp $(LIB_SRCS)

bin/test_power: test_power.cpp test_common.h $(LIB_SRCS) $(HDRS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ test_power.cpp $(LIB_SRCS)

clean:
	rm -rf bin
