# Build the universal host SDK for native tests on either Mac architecture.
MAC_DIR := $(TEST_DIR)/macos
MAC_SDK := $(MAC_DIR)/libzoib.dylib
MAC_HOST := $(MAC_DIR)/libzhost.dylib
TEST_ZOIB := $(MAC_SDK) -L$(MAC_DIR) -lzoib -Wl,-rpath,@loader_path/../macos
TEST_ZHOST := $(MAC_HOST) -L$(MAC_DIR) -lzhost -Wl,-rpath,@loader_path/../macos
TEST_GC := -Wl,-dead_strip

$(MAC_SDK): FORCE | check-dirs
	mkdir -p $(@D)
	$(call step,MACSDK) $(HOSTCC) $(SDK_FLAGS) -Ihost/libzoib -fvisibility=hidden \
	    -arch arm64 -arch x86_64 -dynamiclib -install_name @rpath/$(@F) $(SDK_SRC) -lz -o $@

# Only these two modules are needed for the I/Q and function ID tests.
$(MAC_HOST): FORCE | check-dirs
	mkdir -p $(@D)
	$(call step,MACDSP) $(HOSTCC) $(DSP_FLAGS) -std=c99 -Ifirmware/lib -dynamiclib \
	    -install_name @rpath/$(@F) $(NATIVE_CORE) $(module)/iq/iq.c $(module)/slope/slope.c -o $@

# Reuse the POSIX file helpers. The driver links no MIDI or JACK backend.
MAC_ASSETS := $(addprefix host/zoib/,commands.c usage.c cmd_help.c cmd_ir.c cmd_nam.c asset.c files.c result.c)
$(MAC_DIR)/assets: ../test/assets.c $(MAC_SDK)
	$(call step,MACLD) $(HOSTCC) $(SDK_FLAGS) -Ihost/zoib -Ihost/zoib/linux \
	    $< $(MAC_ASSETS) -L$(MAC_DIR) -lzoib -Wl,-rpath,@loader_path -o $@

.PHONY: test/macos
test/macos: test $(MAC_DIR)/assets
	$(call step,TEST,macos) $(PYTHON) ../test/macos.py $(MAC_DIR)
