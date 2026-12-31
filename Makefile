#
# make
# make all      -- build everything: build/neo-dos and the package
#
# make run      -- build and start build/neo-dos; the first start installs MS-DOS
#
# make test     -- run all tests
#
# make app      -- same as make all; the package is build/Neo-DOS.app, on Linux build/Neo-DOS.AppDir
#
# make pkg      -- on macOS: build/Neo-DOS.pkg, which installs the app with the Installer
#
# make appimage -- on Linux: build/Neo-DOS-x86_64.AppImage, the app as one file
#
# make install  -- install Neo-DOS.app to /Applications, on Linux the programs to /usr/local
#
# make clean    -- remove build files; the downloads in third_party and the installed MS-DOS in ~/.msdos stay
#
# CMake does the work (CMakeLists.txt); docs/Building.md.
#
PREFIX       = /usr/local
APPLICATIONS = /Applications
JOBS         = $(shell getconf _NPROCESSORS_ONLN)
BUILD        = cmake --build build --parallel $(JOBS) --target

.PHONY: all run test app pkg appimage install clean

all: app

build/CMakeCache.txt:
	cmake -S . -B build $(if $(shell command -v ninja),-G Ninja)

run: build/CMakeCache.txt
	$(BUILD) neo-dos
	build/neo-dos

test:
	python3 tools/test_public.py

app pkg appimage: build/CMakeCache.txt
	$(BUILD) $@

install: app
ifeq ($(shell uname -s),Darwin)
	rm -rf "$(APPLICATIONS)/Neo-DOS.app"
	cp -R build/Neo-DOS.app "$(APPLICATIONS)/"
else
	mkdir -p "$(PREFIX)"
	cp -R build/Neo-DOS.AppDir/usr/. "$(PREFIX)/"
endif

clean:
	rm -rf build
