# Compatibility entry points for MSYS2 UCRT64.
.PHONY: all test clean

all:
	cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build --target WirelessBatteryHub --parallel
	cmake -E copy_if_different build/WirelessBatteryHub.exe WirelessBatteryHub.exe

test:
	cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
	cmake --build build --parallel
	ctest --test-dir build --output-on-failure

clean:
	cmake --build build --target clean
	cmake -E rm -f WirelessBatteryHub.exe
