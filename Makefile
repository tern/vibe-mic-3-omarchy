CXX      ?= c++
PKGCONF  ?= pkg-config
PREFIX   ?= $(HOME)/.local
CXXFLAGS ?= -O2 -Wall -Wextra
STDFLAGS := -std=c++17 -pthread
USB_CFLAGS := $(shell $(PKGCONF) --cflags libusb-1.0)
USB_LIBS   := $(shell $(PKGCONF) --libs libusb-1.0)

TARGET := vibe-mic-3
SRCS   := src/main.cpp src/power.cpp

.PHONY: all test install clean

all: $(TARGET)

$(TARGET): $(SRCS) src/api.h src/usb.hpp src/pulse.hpp src/config.hpp src/link_linux.hpp \
           src/bridge/DeviceSettings.hpp src/bridge/MicIdentity.hpp src/bridge/MicTelemetry.hpp
	$(CXX) $(STDFLAGS) $(CXXFLAGS) $(USB_CFLAGS) -Isrc $(SRCS) -o $(TARGET) $(USB_LIBS)

test:
	./test.sh

install: $(TARGET)
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 $(TARGET) "$(DESTDIR)$(PREFIX)/bin/$(TARGET)"

clean:
	rm -f $(TARGET) tests/test_bridge tests/test_pulse
