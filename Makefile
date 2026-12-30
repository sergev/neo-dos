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
# make install  -- install Neo-DOS.app to /Applications, on Linux the programs to /usr/local
#
# make clean    -- remove build files; the installed MS-DOS in ~/.msdos stays
#
PYTHON       = python3
PREFIX       = /usr/local
APPLICATIONS = /Applications

.PHONY: all run test app pkg install clean

all: app

run:
	$(PYTHON) build.py
	build/neo-dos

test:
	$(PYTHON) tools/test_public.py

app:
	$(PYTHON) build.py app

pkg:
	$(PYTHON) build.py app --pkg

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
