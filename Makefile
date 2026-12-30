#
# make
# make all      -- build everything
#
# make test     -- run all tests
#
# make app      -- make the package: build/Neo-DOS.app, on Linux build/Neo-DOS.AppDir
#
# make install  -- install Neo-DOS.app to /Applications, on Linux the programs to /usr/local
#
# make clean    -- remove build files; the installed MS-DOS in ~/.msdos stays
#
PYTHON       = python3
PREFIX       = /usr/local
APPLICATIONS = /Applications

.PHONY: all test app install clean

all:
	$(PYTHON) build.py

test:
	$(PYTHON) tools/test_public.py

app:
	$(PYTHON) build.py app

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
