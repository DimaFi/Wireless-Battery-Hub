# Windows: MSYS2 UCRT64 or MinGW-w64
CXX = g++
CXXFLAGS = -std=c++17 -Os -Wall -Wno-missing-field-initializers -ffunction-sections -fdata-sections -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00
LDFLAGS = -municode -mwindows -static -s -Wl,--gc-sections
LIBS = -lhid -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lcomctl32 -lgdi32 -lruntimeobject -lws2_32 -lshell32
DRIVERS = $(filter-out src/drivers/airpods.cpp src/drivers/galaxy_buds.cpp src/drivers/phonelink.cpp src/drivers/headsetcontrol.cpp,$(wildcard src/drivers/*.cpp))
SRC = src/main.cpp src/devices.cpp src/hid.cpp $(DRIVERS)
OBJ = $(patsubst src/%.cpp,build/%.o,$(SRC))

WirelessBatteryHub.exe: $(OBJ)
	$(CXX) $(LDFLAGS) $^ -o $@ $(LIBS)

build/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(OBJ:.o=.d)

clean:
	rm -rf build WirelessBatteryHub.exe

.PHONY: clean
