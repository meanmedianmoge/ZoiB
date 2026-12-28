# Build a standalone universal CLI. Only the tests load the SDK dylib.
MAC_DIR := $(TEST_DIR)/macos
MAC_SDK := $(MAC_DIR)/libzoib.dylib
MAC_HOST := $(MAC_DIR)/libzhost.dylib
MAC_ARCH := -arch arm64 -arch x86_64 -mmacosx-version-min=11.0
MAC_FLAGS := $(SDK_FLAGS) -Ihost/zoib -Ihost/zoib/macos -fblocks
MAC_LIBS := -framework CoreMIDI -framework CoreFoundation
TEST_ZOIB := $(MAC_SDK) -L$(MAC_DIR) -lzoib -Wl,-rpath,@loader_path/../macos
TEST_ZHOST := $(MAC_HOST) -L$(MAC_DIR) -lzhost -Wl,-rpath,@loader_path/../macos
TEST_GC := -Wl,-dead_strip

$(MAC_SDK): FORCE | check-dirs
	mkdir -p $(@D)
	$(call step,MACSDK) $(HOSTCC) $(SDK_FLAGS) -Ihost/libzoib -fvisibility=hidden \
	    -arch arm64 -arch x86_64 -dynamiclib -install_name @rpath/$(@F) $(SDK_SRC) -lz -o $@

$(MAC_HOST): FORCE | check-dirs
	mkdir -p $(@D)
	$(call step,MACDSP) $(HOSTCC) $(DSP_FLAGS) -std=c99 -Ifirmware/lib -dynamiclib \
	    -install_name @rpath/$(@F) $(DSP_SRC) -o $@

$(MAC_DIR)/native.inc: $(MAC_HOST) $(NATIVE_READMES)
	$(call step,GEN) $(PYTHON) build/catalog.py $< $(NATIVE_READMES) > $@.new
	mv $@.new $@

$(MAC_CLI): $(MAC_DIR)/native.inc
	mkdir -p $(@D)
	$(call step,MACLD) $(HOSTCC) $(MAC_FLAGS) $(MAC_ARCH) -Ihost/libzoib -I$(MAC_DIR) \
	    -I$(FW_DIR) -DZOIB_FW_VERSION=0x$(FW_VERSION) $(MAC_SRC) $(SDK_SRC) \
	    $(HOSTLDFLAGS) $(MAC_LIBS) -lz -o $@
	$(call step,SIGN) codesign --force --sign - --timestamp=none $@

.PHONY: macos test/macos package/macos
macos: $(MAC_CLI)
package/macos: macos
	$(call step,ZIP,$(MAC_CLI).zip) $(PYTHON) build/release.py

test/macos: test package/macos $(MAC_DIR)/coremidi
	$(call step,TEST,coremidi) $(MAC_DIR)/coremidi
	$(call step,TEST,macos) $(PYTHON) ../test/macos.py $(MAC_DIR) $(MAC_CLI)

$(MAC_DIR)/coremidi: FORCE | check-dirs
	mkdir -p $(@D)
	$(call step,MACLD) $(HOSTCC) $(MAC_FLAGS) -UNDEBUG ../test/coremidi.c \
	    host/zoib/posix.c shared/wire/zlink.c $(MAC_LIBS) -o $@

# Explicit local release action. CI and ordinary builds need no credentials.
.PHONY: notarize/macos
notarize/macos: test/macos
	$(call step,NOTARY,$(MAC_CLI)) $(PYTHON) build/notarize.py
