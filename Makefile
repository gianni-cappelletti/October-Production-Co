# October Production Co. - Multi-Plugin Monorepo Build System
#
# Adding a new plugin:
#   1. Add directory under plugins/<name>/
#   2. Add to JUCE_PLUGINS (and VCV_PLUGINS if applicable) below
#   3. Add configure/test presets to CMakePresets.json
#   4. Add CMakeLists.txt entries in root CMakeLists.txt

.DEFAULT_GOAL := help

# ── Plugin registry ─────────────────────────────────────────────
JUCE_PLUGINS := octobir octobass octocrunch
VCV_PLUGINS  := octobir
LV2_PLUGINS  := octobass
ALL_PLUGINS  := $(sort $(JUCE_PLUGINS) $(VCV_PLUGINS) $(LV2_PLUGINS))

# ── Platform detection ──────────────────────────────────────────
UNAME_S := $(shell uname -s)
NPROC   := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
# Test binaries are built with ASan (-fsanitize=address) via CMake presets.
# On Linux, LSan (leak detection) is supported on top of ASan.
# On macOS, Apple Clang does not support LSan — ASan alone handles memory errors.
# Note: macOS `leaks` tool is incompatible with ASan's malloc replacement.
ifeq ($(UNAME_S),Darwin)
    TEST_RUNNER :=
    HOST_ARCH       := $(shell uname -m)
    MACOS_ARCH_FLAG := -DCMAKE_OSX_ARCHITECTURES=$(HOST_ARCH) -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
else
    TEST_RUNNER := ASAN_OPTIONS=detect_leaks=1
    MACOS_ARCH_FLAG :=
endif

ALL_SOURCES  := $(shell find libs plugins -name "*.cpp" -o -name "*.hpp" -o -name "*.h")
CORE_SOURCES := $(shell find libs/octobir-core/src -name "*.cpp")
VCV_SOURCES  := $(shell find plugins/octobir/vcv-rack/src -name "*.cpp" 2>/dev/null)

# ── Convenience aggregate targets ──────────────────────────────
.PHONY: octobir octobass octocrunch all test core header-opc header-octobir header-octobass header-octocrunch help clean tidy format license
.PHONY: octobir-juce octobir-vcv octobass-juce octobass-lv2 octobass-lv2-ttl octobass-lv2-modgui
.PHONY: octobass-mod-desktop mod-sim mod-sim-check mod-sim-cpu mod-sim-valgrind
.PHONY: test-octobir test-octobir-core test-octobir-juce test-octobir-vcv
.PHONY: test-octobass test-octobass-core test-octobass-juce test-octobass-lv2
.PHONY: bench-octobass-core
.PHONY: octocrunch-juce test-octocrunch test-octocrunch-core test-octocrunch-juce

header-opc:
	@./scripts/show-header.sh opc

header-octobir:
	@./scripts/show-header.sh octobir

header-octobass:
	@./scripts/show-header.sh octobass

header-octocrunch:
	@./scripts/show-header.sh octocrunch

help: header-opc
	@echo "Usage: make <target>"
	@echo ""
	@echo "Build and install:"
	@echo "  make octobir          - Build all OctobIR formats (JUCE + VCV)"
	@echo "  make octobir-juce     - Build and install OctobIR JUCE plugin"
	@echo "  make octobir-vcv      - Build and install OctobIR VCV plugin"
	@echo "  make octobass         - Build all OctoBASS formats (JUCE)"
	@echo "  make octobass-juce    - Build and install OctoBASS JUCE plugin"
	@echo "  make octobass-lv2     - Build and install OctoBASS LV2 plugin (MOD Audio)"
	@echo "  make octobass-lv2-ttl - Regenerate the committed OctoBASS LV2 plugin TTL"
	@echo "  make octobass-lv2-modgui - Regenerate the committed OctoBASS modgui assets"
	@echo "  make octocrunch       - Build all OctoCRUNCH formats (JUCE)"
	@echo "  make octocrunch-juce  - Build and install OctoCRUNCH JUCE plugin"
	@echo "  make octobass-mod-desktop - Install OctoBASS LV2 and bundled tones into MOD Desktop (macOS)"
	@echo "  make mod-sim          - Run mod-ui + mod-host with OctoBASS in a container (http://localhost:18888)"
	@echo "  make mod-sim-check    - Run browser UI checks against a running mod-sim"
	@echo "  make mod-sim-cpu      - Time OctoBASS against MOD's NAM plugin (Dwarf CPU estimate)"
	@echo "  make mod-sim-valgrind - Run the LV2 tests under valgrind (Linux arm64)"
	@echo "  make core             - Build core libraries only (debug)"
	@echo ""
	@echo "Testing (with ASan + leak detection):"
	@echo "  make test             - Run all tests"
	@echo "  make test-octobir     - Run all OctobIR tests"
	@echo "  make test-octobir-core  - Run octobir-core unit tests"
	@echo "  make test-octobir-juce  - Run OctobIR JUCE plugin tests"
	@echo "  make test-octobir-vcv   - Run OctobIR VCV plugin tests"
	@echo "  make test-octobass        - Run all OctoBASS tests"
	@echo "  make test-octobass-core - Run octobass-core unit tests"
	@echo "  make test-octobass-juce - Run OctoBASS JUCE plugin tests"
	@echo "  make test-octobass-lv2  - Run OctoBASS LV2 plugin tests"
	@echo "  make test-octocrunch    - Run all OctoCRUNCH tests"
	@echo "  make test-octocrunch-core - Run octocrunch-core unit tests"
	@echo "  make test-octocrunch-juce - Run OctoCRUNCH JUCE plugin tests"
	@echo ""
	@echo "Benchmarks:"
	@echo "  make bench-octobass-core - Build the octobass-core real-time load benchmark"
	@echo ""
	@echo "Code quality:"
	@echo "  make tidy             - Run formatting, static analysis, and license checks"
	@echo "  make format           - Auto-format all code with clang-format"
	@echo "  make license          - Check REUSE license compliance"
	@echo ""
	@echo "Other:"
	@echo "  make clean            - Remove all build artifacts"
	@echo "  make help             - Show this help message"
	@echo ""
	@echo "Note: GitHub releases provide pre-built installers for end users"

# ── OctobIR aggregate ──────────────────────────────────────────
octobir: octobir-juce octobir-vcv

octobir-juce: header-octobir
	@echo "Building and installing OctobIR JUCE plugin (Release)..."
ifeq ($(UNAME_S),Darwin)
	@echo "  Target architecture: $(HOST_ARCH)"
endif
	@rm -rf build/release-juce
	@cmake -B build/release-juce \
		-DCMAKE_BUILD_TYPE=Release \
		-DBUILD_OCTOBIR_JUCE=ON \
		-DBUILD_OCTOBIR_VCV=OFF \
		-DBUILD_OCTOBASS=OFF \
		-DBUILD_OCTOBASS_JUCE=OFF \
		-DBUILD_OCTOCRUNCH_JUCE=OFF \
		$(MACOS_ARCH_FLAG)
	@cmake --build build/release-juce --target OctobIR_All --config Release -j$(NPROC)
	@echo ""
	@echo "Installing plugins to system directories..."
	@if [ -e ~/Library/Audio/Plug-Ins/VST3/OctobIR.vst3 ] && [ ! -w ~/Library/Audio/Plug-Ins/VST3/OctobIR.vst3 ]; then \
		echo ""; \
		echo "Error: Existing VST3 plugin is not writable (may be owned by root)."; \
		echo "Please remove it first:"; \
		echo "  sudo rm -rf ~/Library/Audio/Plug-Ins/VST3/OctobIR.vst3"; \
		echo "  sudo rm -rf ~/Library/Audio/Plug-Ins/Components/OctobIR.component"; \
		echo "Then run: make octobir-juce"; \
		echo ""; \
		exit 1; \
	fi
	@rm -rf ~/Library/Audio/Plug-Ins/VST3/OctobIR.vst3
	@cp -rf build/release-juce/plugins/octobir/juce/OctobIR_artefacts/Release/VST3/OctobIR.vst3 \
		~/Library/Audio/Plug-Ins/VST3/
	@echo "  VST3 installed"
	@rm -rf ~/Library/Audio/Plug-Ins/Components/OctobIR.component
	@cp -rf build/release-juce/plugins/octobir/juce/OctobIR_artefacts/Release/AU/OctobIR.component \
		~/Library/Audio/Plug-Ins/Components/
	@echo "  AU installed"
	@echo ""
	@echo "OctobIR JUCE plugin installed:"
	@echo "  VST3: ~/Library/Audio/Plug-Ins/VST3/OctobIR.vst3"
	@echo "  AU:   ~/Library/Audio/Plug-Ins/Components/OctobIR.component"

octobir-vcv: header-octobir
	@cmake --preset dev-octobir-vcv
	@cmake --build build/dev-octobir-vcv --target vcv-plugin-clean || true
	@cmake --build build/dev-octobir-vcv --target vcv-plugin -j$(NPROC)
	@cmake --build build/dev-octobir-vcv --target vcv-plugin-install
	@echo "OctobIR VCV plugin cleaned, built, and installed"

# ── OctoBASS aggregate ─────────────────────────────────────────
octobass: octobass-juce

octobass-juce: header-octobass
	@echo "Building and installing OctoBASS JUCE plugin (Release)..."
ifeq ($(UNAME_S),Darwin)
	@echo "  Target architecture: $(HOST_ARCH)"
endif
	@rm -rf build/release-octobass-juce
	@cmake -B build/release-octobass-juce \
		-DCMAKE_BUILD_TYPE=Release \
		-DBUILD_OCTOBIR=OFF \
		-DBUILD_OCTOBIR_JUCE=OFF \
		-DBUILD_OCTOBIR_VCV=OFF \
		-DBUILD_OCTOBASS_JUCE=ON \
		-DBUILD_OCTOCRUNCH_JUCE=OFF \
		$(MACOS_ARCH_FLAG)
	@cmake --build build/release-octobass-juce --target OctoBASS_All --config Release -j$(NPROC)
	@echo ""
	@echo "Installing plugins to system directories..."
	@if [ -e ~/Library/Audio/Plug-Ins/VST3/OctoBASS.vst3 ] && [ ! -w ~/Library/Audio/Plug-Ins/VST3/OctoBASS.vst3 ]; then \
		echo ""; \
		echo "Error: Existing VST3 plugin is not writable (may be owned by root)."; \
		echo "Please remove it first:"; \
		echo "  sudo rm -rf ~/Library/Audio/Plug-Ins/VST3/OctoBASS.vst3"; \
		echo "  sudo rm -rf ~/Library/Audio/Plug-Ins/Components/OctoBASS.component"; \
		echo "Then run: make octobass-juce"; \
		echo ""; \
		exit 1; \
	fi
	@rm -rf ~/Library/Audio/Plug-Ins/VST3/OctoBASS.vst3
	@cp -rf build/release-octobass-juce/plugins/octobass/juce/OctoBASS_artefacts/Release/VST3/OctoBASS.vst3 \
		~/Library/Audio/Plug-Ins/VST3/
	@echo "  VST3 installed"
	@rm -rf ~/Library/Audio/Plug-Ins/Components/OctoBASS.component
	@cp -rf build/release-octobass-juce/plugins/octobass/juce/OctoBASS_artefacts/Release/AU/OctoBASS.component \
		~/Library/Audio/Plug-Ins/Components/
	@echo "  AU installed"
	@echo ""
	@echo "OctoBASS JUCE plugin installed:"
	@echo "  VST3: ~/Library/Audio/Plug-Ins/VST3/OctoBASS.vst3"
	@echo "  AU:   ~/Library/Audio/Plug-Ins/Components/OctoBASS.component"

# ── OctoCRUNCH aggregate ───────────────────────────────────────
octocrunch: octocrunch-juce

octocrunch-juce: header-octocrunch
	@echo "Building and installing OctoCRUNCH JUCE plugin (Release)..."
ifeq ($(UNAME_S),Darwin)
	@echo "  Target architecture: $(HOST_ARCH)"
endif
	@rm -rf build/release-octocrunch-juce
	@cmake -B build/release-octocrunch-juce \
		-DCMAKE_BUILD_TYPE=Release \
		-DBUILD_OCTOBIR=OFF \
		-DBUILD_OCTOBIR_JUCE=OFF \
		-DBUILD_OCTOBIR_VCV=OFF \
		-DBUILD_OCTOBASS=OFF \
		-DBUILD_OCTOBASS_JUCE=OFF \
		-DBUILD_OCTOCRUNCH_JUCE=ON \
		$(MACOS_ARCH_FLAG)
	@cmake --build build/release-octocrunch-juce --target OctoCRUNCH_All --config Release -j$(NPROC)
	@echo ""
	@echo "Installing plugins to system directories..."
	@if [ -e ~/Library/Audio/Plug-Ins/VST3/OctoCRUNCH.vst3 ] && [ ! -w ~/Library/Audio/Plug-Ins/VST3/OctoCRUNCH.vst3 ]; then \
		echo ""; \
		echo "Error: Existing VST3 plugin is not writable (may be owned by root)."; \
		echo "Please remove it first:"; \
		echo "  sudo rm -rf ~/Library/Audio/Plug-Ins/VST3/OctoCRUNCH.vst3"; \
		echo "  sudo rm -rf ~/Library/Audio/Plug-Ins/Components/OctoCRUNCH.component"; \
		echo "Then run: make octocrunch-juce"; \
		echo ""; \
		exit 1; \
	fi
	@rm -rf ~/Library/Audio/Plug-Ins/VST3/OctoCRUNCH.vst3
	@cp -rf build/release-octocrunch-juce/plugins/octocrunch/juce/OctoCRUNCH_artefacts/Release/VST3/OctoCRUNCH.vst3 \
		~/Library/Audio/Plug-Ins/VST3/
	@echo "  VST3 installed"
	@rm -rf ~/Library/Audio/Plug-Ins/Components/OctoCRUNCH.component
	@cp -rf build/release-octocrunch-juce/plugins/octocrunch/juce/OctoCRUNCH_artefacts/Release/AU/OctoCRUNCH.component \
		~/Library/Audio/Plug-Ins/Components/
	@echo "  AU installed"
	@echo ""
	@echo "OctoCRUNCH JUCE plugin installed:"
	@echo "  VST3: ~/Library/Audio/Plug-Ins/VST3/OctoCRUNCH.vst3"
	@echo "  AU:   ~/Library/Audio/Plug-Ins/Components/OctoCRUNCH.component"

ifeq ($(UNAME_S),Darwin)
    LV2_INSTALL_DIR := $(HOME)/Library/Audio/Plug-Ins/LV2
else
    LV2_INSTALL_DIR := $(HOME)/.lv2
endif

octobass-lv2: header-octobass
	@echo "Building OctoBASS LV2 plugin (Release)..."
	@cmake --preset release-octobass-lv2 $(MACOS_ARCH_FLAG)
	@cmake --build build/release-octobass-lv2 --target octobass-lv2-bundle -j$(NPROC)
	@mkdir -p $(LV2_INSTALL_DIR)
	@rm -rf "$(LV2_INSTALL_DIR)/OctoBASS.lv2"
	@rm -rf "$(LV2_INSTALL_DIR)/OctoBASS.lv2"
	@cp -R build/release-octobass-lv2/plugins/octobass/lv2/OctoBASS.lv2 $(LV2_INSTALL_DIR)/
	@echo "OctoBASS LV2 plugin installed: $(LV2_INSTALL_DIR)/OctoBASS.lv2"

octobass-lv2-ttl:
	@cmake --preset release-octobass-lv2 $(MACOS_ARCH_FLAG)
	@cmake --build build/release-octobass-lv2 --target octobass-lv2-ttlgen -j$(NPROC)
	@./build/release-octobass-lv2/plugins/octobass/lv2/octobass-lv2-ttlgen plugins/octobass/lv2/bundle

octobass-lv2-modgui:
	@cmake -B build/octobass-modgui-renderer -DCMAKE_BUILD_TYPE=Release \
		-DBUILD_OCTOBIR=OFF -DBUILD_OCTOBIR_JUCE=OFF -DBUILD_OCTOBIR_VCV=OFF \
		-DBUILD_OCTOBASS_JUCE=OFF -DBUILD_OCTOCRUNCH_JUCE=OFF -DBUILD_OCTOBASS_LV2_MODGUI_RENDERER=ON $(MACOS_ARCH_FLAG)
	@cmake --build build/octobass-modgui-renderer --target octobass-modgui-renderer -j$(NPROC)
	@./build/octobass-modgui-renderer/plugins/octobass/lv2/octobass-modgui-renderer_artefacts/Release/octobass-modgui-renderer \
		plugins/octobass/lv2/bundle/modgui
	@cp libs/juce-ui-shared/Resources/Fonts/PressStart2P-OFL.txt plugins/octobass/lv2/bundle/modgui/

MOD_DESKTOP_DIR := $(HOME)/Documents/MOD Desktop

octobass-mod-desktop: header-octobass
	@cmake --preset release-octobass-lv2 $(MACOS_ARCH_FLAG)
	@cmake --build build/release-octobass-lv2 --target octobass-lv2-bundle -j$(NPROC)
	@mkdir -p "$(MOD_DESKTOP_DIR)/lv2" "$(MOD_DESKTOP_DIR)/user-files/NAM Models" \
		"$(MOD_DESKTOP_DIR)/user-files/Speaker Cabinets IRs"
	@rm -rf "$(MOD_DESKTOP_DIR)/lv2/OctoBASS.lv2"
	@cp -R build/release-octobass-lv2/plugins/octobass/lv2/OctoBASS.lv2 "$(MOD_DESKTOP_DIR)/lv2/"
	@cp tones/nam_captures/*.nam "$(MOD_DESKTOP_DIR)/user-files/NAM Models/"
	@cp tones/impulse_responses/*.wav "$(MOD_DESKTOP_DIR)/user-files/Speaker Cabinets IRs/"
	@echo "OctoBASS installed for MOD Desktop: $(MOD_DESKTOP_DIR)/lv2/OctoBASS.lv2"
	@echo "Bundled tones copied to $(MOD_DESKTOP_DIR)/user-files"
	@echo "Restart MOD Desktop (Stop, then Start) to rescan plugins"

mod-sim:
	@docker build -t opc-mod-sim scripts/mod-sim
	@docker rm -f opc-mod-sim >/dev/null 2>&1 || true
	@echo "mod-ui will be at http://localhost:18888 once OctoBASS has built"
	@docker run --rm --name opc-mod-sim -p 127.0.0.1:18888:8888 \
		-v "$(CURDIR)":/src:ro -v opc-mod-sim-work:/work opc-mod-sim

mod-sim-check:
	@./scripts/mod-sim/run-ui-check.sh

mod-sim-cpu:
	@docker build -q -t opc-mod-sim scripts/mod-sim >/dev/null
	@docker run --rm --entrypoint bash -v "$(CURDIR)":/src:ro -v opc-mod-sim-work:/work opc-mod-sim \
		/src/scripts/mod-sim/cpu-calibration.sh

mod-sim-valgrind:
	@docker build -q -t opc-mod-sim scripts/mod-sim >/dev/null
	@docker run --rm --entrypoint bash -v "$(CURDIR)":/src:ro -v opc-mod-sim-work:/work opc-mod-sim \
		/src/scripts/mod-sim/valgrind.sh

# ── Core libraries ─────────────────────────────────────────────
core: header-opc
	@cmake --preset dev
	@cmake --build build/dev --target octobir-core octobass-core -j$(NPROC)
	@echo "Core libraries built"

# ── Benchmarks ─────────────────────────────────────────────────
bench-octobass-core: header-octobass
	@cmake --preset bench-octobass-core $(MACOS_ARCH_FLAG)
	@cmake --build build/bench-octobass-core --target octobass-core-bench -j$(NPROC)
	@echo "Benchmark built: build/bench-octobass-core/libs/octobass-core/bench/octobass-core-bench"

# ── Test targets ───────────────────────────────────────────────
test: test-octobir test-octobass test-octocrunch

test-octobir: test-octobir-core test-octobir-juce test-octobir-vcv

test-octobir-core:
	@rm -rf build/test-octobir-core
	@cmake --preset test-octobir-core
	@cmake --build build/test-octobir-core --target octobir-core-tests -j$(NPROC)
	@echo "Running octobir-core tests..."
	@$(TEST_RUNNER) ./build/test-octobir-core/libs/octobir-core/tests/octobir-core-tests

test-octobir-juce:
	@rm -rf build/test-octobir-juce
	@cmake --preset test-octobir-juce
	@cmake --build build/test-octobir-juce --target octobir-plugin-tests -j$(NPROC)
	@echo "Running OctobIR JUCE plugin tests..."
	@$(TEST_RUNNER) ./build/test-octobir-juce/plugins/octobir/juce/tests/octobir-plugin-tests

test-octobir-vcv:
	@rm -rf build/test-octobir-vcv
	@cmake --preset test-octobir-vcv
	@cmake --build build/test-octobir-vcv --target octobir-vcv-tests -j$(NPROC)
	@echo "Running OctobIR VCV plugin tests..."
	@$(TEST_RUNNER) ./build/test-octobir-vcv/plugins/octobir/vcv-rack/tests/octobir-vcv-tests

test-octobass: test-octobass-core test-octobass-juce test-octobass-lv2

test-octocrunch: test-octocrunch-core test-octocrunch-juce

test-octocrunch-core:
	@rm -rf build/test-octocrunch-core
	@cmake --preset test-octocrunch-core
	@cmake --build build/test-octocrunch-core --target octocrunch-core-tests -j$(NPROC)
	@echo "Running octocrunch-core tests..."
	@$(TEST_RUNNER) ./build/test-octocrunch-core/libs/octocrunch-core/tests/octocrunch-core-tests

test-octocrunch-juce:
	@rm -rf build/test-octocrunch-juce
	@cmake --preset test-octocrunch-juce
	@cmake --build build/test-octocrunch-juce --target octocrunch-plugin-tests -j$(NPROC)
	@echo "Running OctoCRUNCH JUCE plugin tests..."
	@$(TEST_RUNNER) ./build/test-octocrunch-juce/plugins/octocrunch/juce/tests/octocrunch-plugin-tests

test-octobass-core:
	@rm -rf build/test-octobass-core
	@cmake --preset test-octobass-core
	@cmake --build build/test-octobass-core --target octobass-core-tests -j$(NPROC)
	@echo "Running octobass-core tests..."
	@$(TEST_RUNNER) ./build/test-octobass-core/libs/octobass-core/tests/octobass-core-tests

test-octobass-juce:
	@rm -rf build/test-octobass-juce
	@cmake --preset test-octobass-juce
	@cmake --build build/test-octobass-juce --target octobass-plugin-tests -j$(NPROC)
	@echo "Running OctoBASS JUCE plugin tests..."
	@$(TEST_RUNNER) ./build/test-octobass-juce/plugins/octobass/juce/tests/octobass-plugin-tests

test-octobass-lv2:
	@rm -rf build/test-octobass-lv2
	@cmake --preset test-octobass-lv2
	@cmake --build build/test-octobass-lv2 --target octobass-lv2-tests -j$(NPROC)
	@echo "Running OctoBASS LV2 plugin tests..."
	@$(TEST_RUNNER) ./build/test-octobass-lv2/plugins/octobass/lv2/tests/octobass-lv2-tests

# ── Clean ──────────────────────────────────────────────────────
clean:
	@rm -rf build
	@echo "All build artifacts cleaned"

# ── Code quality ───────────────────────────────────────────────
tidy:
	@echo "Checking code formatting..."
	@if ! command -v clang-format &> /dev/null; then \
		echo "Error: clang-format not installed. Run ./scripts/setup-dev.sh"; \
		exit 1; \
	fi
	@echo $(ALL_SOURCES) | xargs clang-format --dry-run --Werror --style=file || \
		(echo "Error: Code is not properly formatted. Run 'make format' to fix." && exit 1)
	@echo "Code formatting verified"
	@echo ""
	@echo "Running static analysis..."
	@if ! command -v clang-tidy &> /dev/null; then \
		echo "Error: clang-tidy not installed. Run ./scripts/setup-dev.sh"; \
		exit 1; \
	fi
	@printf '%s\n' $(CORE_SOURCES) | xargs -I {} clang-tidy {} -- \
		-I./libs/octobir-core/include \
		-I./third_party/WDL/WDL \
		-I./third_party \
		-I./third_party/pffft/include/pffft \
		-std=c++11 || \
		(echo "Error: Static analysis found issues" && exit 1)
	@if [ -n "$$RACK_DIR" ] && [ -d "$$RACK_DIR" ]; then \
		printf '%s\n' $(VCV_SOURCES) | xargs -I {} clang-tidy {} -- \
			-I./libs/octobir-core/include \
			-I./third_party/WDL/WDL \
			-I./third_party \
			-I$$RACK_DIR/include \
			-I$$RACK_DIR/dep/include \
			-std=c++11 || \
			(echo "Error: Static analysis found issues in VCV plugin" && exit 1); \
	else \
		echo "  Skipping VCV plugin analysis (RACK_DIR not set or not found)"; \
	fi
	@echo "Static analysis passed"
	@echo ""
	@$(MAKE) --no-print-directory license
	@echo ""
	@echo "All code quality checks passed"

license:
	@echo "Checking license compliance..."
	@if ! command -v reuse &> /dev/null; then \
		echo "Error: reuse not installed. Run ./scripts/setup-dev.sh"; \
		exit 1; \
	fi
	@reuse lint
	@echo "License compliance verified"

format:
	@echo "Formatting code..."
	@if ! command -v clang-format &> /dev/null; then \
		echo "Error: clang-format not installed. Run ./scripts/setup-dev.sh"; \
		exit 1; \
	fi
	@echo $(ALL_SOURCES) | xargs clang-format -i --style=file
	@echo "Code formatted"
