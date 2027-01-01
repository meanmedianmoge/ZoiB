# Host C tests. The optional CLI suite also needs JACK development headers.
# Run one runner with make test/NAME, one greatest test with .obj/host/test/NAME/NAME -t TEST.
# Output goes to .obj/host/test/NAME/NAME.log, shown on failure; verbose=1
# runs each runner with -v and prints its output.
.PHONY: test
TEST_DIR := .obj/host/test
TEST_FLAGS := $(HOST_FLAGS) -Wall -Wextra -Werror -UNDEBUG
# Files in the library column are prerequisites; the link uses only its flags.
ifeq ($(shell uname -s),Darwin)
include host/macos.mk
else
TEST_ZOIB := $(SDK)/lib/libzoib.so -L$(SDK)/lib -lzoib -Wl,-rpath,$(abspath $(SDK)/lib)
TEST_ZHOST := $(NATIVE)/libzhost.so -L$(NATIVE) -lzhost -Wl,-rpath,$(abspath $(NATIVE))
TEST_GC := -Wl,--gc-sections
endif

# Sources under ../test/ compile to $(TEST_DIR)/NAME/test/, the rest mirror src/.
define test-cc
mkdir -p $(@D)
$(call step,HOSTCC,$<) $(HOSTCC) $(flags) $(source_flags) -MMD -MP -c $< -o $@
endef

# $(call test-source-flags,name,SOURCE:FLAG ...)
test-source-flags = $(foreach p,$(2),$(eval $(call objects,$(TEST_DIR)/$(1),$(patsubst \
    ../%,%,$(word 1,$(subst :, ,$(p))))): private source_flags += $(word 2,$(subst :, ,$(p)))))

# $(call host-test,name,sources,compile flags,link libraries and files,SOURCE:FLAG ...)
define host-test
$(1)_test_objs := $$(call objects,$(TEST_DIR)/$(1),$$(patsubst ../%,%,$(2)))
$(TEST_DIR)/$(1)/config: private config = $$(HOSTCC) $(TEST_FLAGS) $(3) $$(HOSTLDFLAGS) $(4) $(2) $(5)
$$($(1)_test_objs): private flags = $(TEST_FLAGS) $(3)
$$(filter $(TEST_DIR)/$(1)/test/%,$$($(1)_test_objs)): $(TEST_DIR)/$(1)/test/%.o: ../test/%.c \
        $(TEST_DIR)/$(1)/config Makefile host/Makefile host/test.mk
	$$(test-cc)
$$(filter-out $(TEST_DIR)/$(1)/test/%,$$($(1)_test_objs)): $(TEST_DIR)/$(1)/%.o: %.c \
        $(TEST_DIR)/$(1)/config Makefile host/Makefile host/test.mk
	$$(test-cc)
$$(call test-source-flags,$(1),$(5))
-include $$($(1)_test_objs:.o=.d)
$(TEST_DIR)/$(1)/$(1): $$($(1)_test_objs) $(filter-out -%,$(4))
	$$(call step,HOSTLD) $$(HOSTCC) $$($(1)_test_objs) $$(HOSTLDFLAGS) $(filter -%,$(4)) -o $$@
.PHONY: test/$(1)
test/$(1): $(TEST_DIR)/$(1)/$(1)
	$$(call step,TEST,$(1)) $(if $(filter 1,$(verbose)),$$< -v,$$< > $$<.log 2>&1 || { cat $$<.log; exit 1; })
test: test/$(1)
endef

TEST_FW := -Ifirmware/include -Ifirmware/native
TEST_NATIVE := -std=c11 -DZOIB_HOST $(TEST_FW)

# Generate the loader's code bounds and hook guards from the firmware ABI.
# Host tests need neither the stock binary nor the Blackfin toolchain.
$(TEST_DIR)/fwlayout/fwlayout.h: $(ABI) build/syms.py | check-dirs
	$(call step,GEN) $(PYTHON) build/syms.py $(@D)

TEST_ZPK_SRC := $(ZPK_SRC) firmware/zpk/load.c firmware/zpk/hooks.c firmware/zpk/zpk_hooks.c \
                firmware/boot/interfaces.c firmware/boot/zgraph.c
$(eval $(call host-test,zpk,../test/zpk.c $(TEST_ZPK_SRC),$(TEST_NATIVE) -I$(TEST_DIR)/fwlayout,-lz))
$(zpk_test_objs): $(TEST_DIR)/fwlayout/fwlayout.h

$(eval $(call host-test,clock,../test/clock.c,-std=c11 -Ihost/libzoib/include,$(TEST_ZOIB)))
TEST_SDK_MOCK := -std=c11 -Ihost/libzoib -Ihost/libzoib/include -ffunction-sections
$(eval $(call host-test,inventory,../test/inventory.c host/libzoib/monitor.c $(ZPK_SRC),$(TEST_SDK_MOCK),$(TEST_GC) -lz))
$(eval $(call host-test,sd-client,../test/sd-client.c host/libzoib/sd.c,$(TEST_SDK_MOCK),$(TEST_GC) -lz))
$(eval $(call host-test,graph,../test/graph.c host/libzoib/patch/graph.c,-std=c11 -Ihost/libzoib -Ihost/libzoib/include -Ihost/libzoib/patch,))
$(eval $(call host-test,ir,../test/ir.c host/libzoib/ir.c,-std=c11 -Ihost/libzoib -Ihost/libzoib/include,-lm))
$(eval $(call host-test,reset,../test/reset.c host/libzoib/session.c host/libzoib/monitor.c shared/wire/zlink.c,$(TEST_NATIVE) -Ihost/libzoib/include -Ihost/libzoib -ffunction-sections,$(TEST_GC) -lz))
$(eval $(call host-test,sched,../test/sched.c firmware/boot/sched.c,$(TEST_NATIVE),))
$(eval $(call host-test,history,../test/history.c,$(TEST_NATIVE),$(TEST_ZHOST) -lm))
$(eval $(call host-test,modules,../test/modules.c,$(TEST_NATIVE),$(TEST_ZHOST) -lm))
$(eval $(call host-test,iq,../test/iq.c,$(TEST_NATIVE),$(TEST_ZHOST) -lm))
$(eval $(call host-test,pitchcv,../test/pitchcv.c firmware/native/firmware.c $(PROXY_SRC),$(TEST_NATIVE) -Ifirmware/lib,-lm))
$(eval $(call host-test,nam_memory,../test/nam_memory.c,$(TEST_NATIVE) -Ifirmware/lib -Ifirmware/packages/module/nam,))
$(eval $(call host-test,conv,../test/conv.c ../test/conv-cache.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ifirmware/lib -Ifirmware/native -Ifirmware/packages/module/conv,-lm,../test/conv.c:-fsanitize=thread))
$(eval $(call host-test,display,../test/display.c host/libzoib/panel.c host/libzoib/display.c host/libzoib/render.c host/zoib/display.c host/zoib/render.c,-std=c11 -DZOIB_HOST -Ifirmware/include -Ihost/libzoib -Ihost/libzoib/include,))

# Fork-specific regressions. The older assert-based binaries ignore -v.
TEST_SDMIDI := firmware/packages/service/sdmidi
TEST_SD := -std=c99 -DZOIB_HOST $(TEST_FW) -I$(TEST_SDMIDI)
$(eval $(call host-test,sdmidi,../test/sdmidi.c $(TEST_SDMIDI)/service.c $(TEST_SDMIDI)/client.c $(LINK_SRC),$(TEST_SD) -Ihost/libzoib/include,$(TEST_ZOIB) -lz))
$(eval $(call host-test,sd-remove,../test/sd-remove.c,$(TEST_SD),))
$(eval $(call host-test,asset,../test/asset.c,$(TEST_SD) -Ifirmware/lib,))
$(eval $(call host-test,load_sd,../test/load_sd.c,$(TEST_SD),))
$(eval $(call host-test,resume,../test/resume.c,$(TEST_SD),))
$(eval $(call host-test,powf,../test/powf.c,$(TEST_NATIVE),))
$(eval $(call host-test,unity,../test/unity.c,$(TEST_NATIVE) -Ifirmware/lib,))
$(eval $(call host-test,plan,../test/plan.c,$(TEST_NATIVE) -Ifirmware/lib,))
$(eval $(call host-test,patch_cache,../test/patch_cache.c,$(TEST_SDK_MOCK) -Ihost/zoib,$(TEST_GC)))
$(eval $(call host-test,patch_wires,../test/patch_wires.c,-std=c11 $(TEST_FW),))
$(eval $(call host-test,metrics,../test/metrics.c $(LINK_SRC),$(TEST_NATIVE) -Ihost/libzoib/include,$(TEST_ZOIB) -lz))
$(eval $(call host-test,patchmid,../test/patchmid.c $(LINK_SRC),$(TEST_NATIVE) -Ihost/libzoib/include,$(TEST_ZOIB) -lz))
$(eval $(call host-test,edit_contract,../test/edit_contract.c $(LINK_SRC),$(TEST_NATIVE) -Ihost/libzoib/include,$(TEST_ZOIB) -lz))
$(eval $(call host-test,patch_transfer,../test/patch_transfer.c $(LINK_SRC),$(TEST_NATIVE) -Ihost/libzoib/include,$(TEST_ZOIB) -lz))
$(eval $(call host-test,function_id,../test/function_id.c firmware/native/firmware.c firmware/packages/system/zbase/proxy.c firmware/boot/zgraph.c,$(TEST_NATIVE) -Ifirmware/lib,-lm))
$(eval $(call host-test,submenu,../test/submenu.c,$(TEST_NATIVE),-lz))

.PHONY: test/zmods test/zpk-layout
test: test/zmods test/zpk-layout
test/zpk-layout: $(firstword $(TEST_ZOIB))
	$(call step,TEST,zpk-layout) $(PYTHON) ../test/zpk_layout.py $< $(if $(filter 1,$(verbose)),-v)

test/zmods:
	$(call step,TEST,zmods) $(PYTHON) ../test/dsp_isolation.py $(if $(filter 1,$(verbose)),-v)

# Optional integration with a separate desktop Librarian checkout.
LIBRARIAN ?= ../../zoia_lib
LIBRARIAN_PYTHON ?= $(PYTHON)
.PHONY: test/librarian
test/librarian: $(TEST_DIR)/patch_transfer/patch_transfer $(firstword $(TEST_ZOIB)) $(TEST_DIR)/modules/modules
	$(call step,TEST,librarian) $(LIBRARIAN_PYTHON) -B ../test/librarian.py "$(LIBRARIAN)" $^ $(if $(filter 1,$(verbose)),-v)

.PHONY: test/cli
test/cli: $(CLI)
	$(call step,TEST,cli) $(PYTHON) ../test/cli.py $(if $(filter 1,$(verbose)),-v)
