BUILD_DIR := build
BUILD_TYPE := Release
UNI_DIR   := build-universal
PLUGINVAL := /Applications/pluginval.app/Contents/MacOS/pluginval
VST3_PATH := $(HOME)/Library/Audio/Plug-Ins/VST3/Reza.vst3
AU_PATH   := $(HOME)/Library/Audio/Plug-Ins/Components/Reza.component

.PHONY: configure build build-universal test test-fast render audit-kits kit-loudness listen-strips audit-voices validate-library gen-library validate validate-installed snapshot clean

# Factory kit files for tools that discover installed presets.
KITS_FACTORY_DIR := $(HOME)/Library/Application Support/Valongo Audio/Reza/Kits/Factory

configure:
	@if [ ! -f "$(BUILD_DIR)/build.ninja" ] \
	 || [ ! -f "$(BUILD_DIR)/vst3_helpers/Reza/shared_defs_$(BUILD_TYPE).txt" ] \
	 || [ ! -f "$(BUILD_DIR)/vst3_helpers/Reza/shared_incs_$(BUILD_TYPE).txt" ]; then \
		cmake -B $(BUILD_DIR) -G Ninja -DCMAKE_BUILD_TYPE=$(BUILD_TYPE); \
	fi

build: configure
	cmake --build $(BUILD_DIR) --target Reza_VST3 Reza_AU reza_factory_kits_install
	./$(BUILD_DIR)/reza_factory_kits_install "$(KITS_FACTORY_DIR)"

# Optional name filters for the tests (any match runs): make test T="factory library".
T ?=

# Universal (x86_64 + arm64) VST3 and AU for CI and releases. Also
# installs them over the local build (COPY_PLUGIN_AFTER_BUILD).
build-universal:
	cmake -B $(UNI_DIR) -G Ninja -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) "-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64"
	cmake --build $(UNI_DIR) --target Reza_VST3 Reza_AU
	@for b in $(UNI_DIR)/*_artefacts/$(BUILD_TYPE)/*/*/Contents/MacOS/*; do \
		lipo "$$b" -verify_arch x86_64 arm64 || { echo "Not universal: $$b"; exit 1; }; \
		echo "universal: $$b"; \
	done

# TEST_BUILD_DIR reuses another configured build, so CI does not compile JUCE twice: make test TEST_BUILD_DIR=build-universal.
TEST_BUILD_DIR ?= $(BUILD_DIR)

test: $(if $(filter $(BUILD_DIR),$(TEST_BUILD_DIR)),configure)
	cmake --build $(TEST_BUILD_DIR) --target reza_tests reza_drag_tests
ifeq ($(strip $(T)),)
	ctest --test-dir $(TEST_BUILD_DIR) --output-on-failure -V
else
	cd $(TEST_BUILD_DIR) && ./reza_tests $(T)
endif

# Skips the tests prefixed slow_ (over ~2 s each); for the inner loop of a step, not to close it.
test-fast: configure
	cmake --build $(BUILD_DIR) --target reza_tests
	cd $(BUILD_DIR) && ./reza_tests --exclude slow_ $(T)

render: configure
	cmake --build $(BUILD_DIR) --target reza_render
	./$(BUILD_DIR)/reza_render

# Kits to audit: "factory" (embedded bank), a folder such as library, or one .rezakit file.
KITS ?= factory

audit-kits: configure
	cmake --build $(BUILD_DIR) --target reza_render
	./$(BUILD_DIR)/reza_render --audit-kits "$(KITS)"

# Loudness (LUFS) and peak of one common pattern per kit; detail in build/audit/kit_loudness.csv.
kit-loudness: configure
	cmake --build $(BUILD_DIR) --target reza_render
	./$(BUILD_DIR)/reza_render --kit-loudness "$(KITS)"

# Listening strips of the library: one voice slot across all kits, one pattern per kit, the Init kits as bypass.
listen-strips: configure
	cmake --build $(BUILD_DIR) --target reza_render
	./$(BUILD_DIR)/reza_render --listen-strips factory

# Audits every library/voices/**/*.rezavoice alone in its type slot.
audit-voices: configure
	cmake --build $(BUILD_DIR) --target reza_render
	./$(BUILD_DIR)/reza_render --audit-voices library

validate-library: configure
	cmake --build $(BUILD_DIR) --target reza_validate_library
	./$(BUILD_DIR)/reza_validate_library library

# Validates library/ and regenerates build/generated/RezaFactoryLibrary.h (also runs on every build/test).
gen-library: configure
	cmake --build $(BUILD_DIR) --target reza_factory_library

validate: build
	$(MAKE) validate-installed

# The same checks on what is installed now, without building: the suite's release script uses it on the Universal build.
validate-installed:
	-killall -9 AudioComponentRegistrar 2>/dev/null || true
	sleep 1
	"$(PLUGINVAL)" --strictness-level 5 --validate-in-process --validate "$(VST3_PATH)"
	"$(PLUGINVAL)" --strictness-level 5 --validate-in-process --validate "$(AU_PATH)"
	auval -v aumu Reza Vlng

SNAPSHOT_ARGS ?=

snapshot: configure
	cmake --build $(BUILD_DIR) --target reza_ui_snapshot
	mkdir -p $(BUILD_DIR)/snapshots
	./$(BUILD_DIR)/reza_ui_snapshot_artefacts/$(BUILD_TYPE)/reza_ui_snapshot $(BUILD_DIR)/snapshots/reza-editor.png $(SNAPSHOT_ARGS)

clean:
	rm -rf $(BUILD_DIR) $(UNI_DIR)
