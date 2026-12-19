CC      ?= cc
CFLAGS  ?= -std=c17 -O2 -Wall -Wextra -Wpedantic
BIN     := build
LIBS    := -lssl -lcrypto -lcjson

all: $(BIN)/xtool $(BIN)/xtool-discover $(BIN)/xtool-ws $(BIN)/xtool-studio

web: $(BIN)/xtool-web

VIDEO_LIBS = $$(pkg-config --libs libavcodec libswscale libavutil)
WEB_LIBS = $$(pkg-config --cflags --libs libevent libpng)

$(BIN)/xtool-web: src/xtool-web.c src/web-design.c src/web-design.h src/web-laser.c src/web-laser.h src/web-live.c src/web-live.h src/web-maint.c src/web-maint.h src/web-color.c src/web-color.h src/web-ink.c src/web-ink.h src/ink-native.c src/ink-native.h src/web-discover.c src/web-discover.h src/web-fit.c src/web-fit.h src/align.c src/align.h $(BIN)/libxtool.o $(BIN)/scene.o $(BIN)/camera.o $(BIN)/job.o $(BIN)/video.o
	$(CC) $(CFLAGS) -o $@ $(filter %.c %.o,$^) $(LIBS) -lturbojpeg -lm -lz -pthread $(VIDEO_LIBS) $(WEB_LIBS)

GUI_SRC := src/gui/main.c src/gui/device.c
$(BIN)/xtool-studio: $(GUI_SRC) src/gui/nk_sdl3.h src/gui/ui.h src/gui/design.h src/gui/control.h src/gui/tools.h src/gui/device.h src/video.h $(BIN)/libxtool.o $(BIN)/scene.o $(BIN)/job.o $(BIN)/camera.o $(BIN)/video.o
	$(CC) -std=gnu17 -O2 -Wall -Wno-unused-function -o $@ $(filter %.c %.o,$^) $(LIBS) \
		$$(pkg-config --cflags --libs sdl3) -lturbojpeg $(VIDEO_LIBS) -lpthread -lm

$(BIN)/video.o: src/video.c src/video.h | $(BIN)
	$(CC) $(CFLAGS) $$(pkg-config --cflags libavcodec libswscale libavutil) -c -o $@ $<

$(BIN)/scene.o: src/scene.c src/scene.h src/xtool.h | $(BIN)
	$(CC) -std=gnu17 -O2 -Wall -Wextra -c -o $@ src/scene.c

$(BIN)/camera.o: src/camera.c src/camera.h | $(BIN)
	$(CC) -std=gnu17 -O2 -Wall -Wextra -Wno-misleading-indentation -c -o $@ src/camera.c

$(BIN)/test_detect: tests/test_detect.c $(BIN)/camera.o
	$(CC) -std=gnu17 -O2 -Wall -Wextra -o $@ $^ -lcjson -lturbojpeg -lm

$(BIN)/job.o: src/job.c src/job.h | $(BIN)
	$(CC) -std=gnu17 -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -c -o $@ src/job.c

$(BIN)/test_align: tests/test_align.c src/align.c src/align.h $(BIN)/job.o
	$(CC) -std=gnu17 -O2 -Wall -Wextra -o $@ tests/test_align.c src/align.c $(BIN)/job.o -lm $$(pkg-config --libs libpng) -lturbojpeg

$(BIN)/test_web_fit: tests/test_web_fit.c src/web-fit.c src/web-fit.h src/align.c src/align.h $(BIN)/camera.o $(BIN)/job.o
	$(CC) -std=gnu17 -O2 -Wall -Wextra -o $@ tests/test_web_fit.c src/web-fit.c src/align.c $(BIN)/camera.o $(BIN)/job.o -lcjson -lturbojpeg -lm $$(pkg-config --libs libpng)

$(BIN)/test_job: tests/test_job.c $(BIN)/job.o
	$(CC) -std=gnu17 -O2 -Wall -Wextra -o $@ $^ -lm

$(BIN)/libxtool.o: src/xtool.c src/xtool.h | $(BIN)
	$(CC) $(CFLAGS) -c -o $@ src/xtool.c

$(BIN)/xtool: src/xtool-cli.c $(BIN)/libxtool.o $(BIN)/scene.o
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS) -lturbojpeg -lm

$(BIN)/xtool-ws: src/xtool-ws.c | $(BIN)
	$(CC) $(CFLAGS) -o $@ $< -lssl -lcrypto

$(BIN)/xtool-discover: src/xtool-discover.c | $(BIN)
	$(CC) $(CFLAGS) -o $@ $<

$(BIN)/test_frame: tests/test_frame.c $(BIN)/libxtool.o
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

$(BIN)/test_web_design: tests/test_web_design.c src/web-design.c src/web-design.h $(BIN)/job.o
	$(CC) $(CFLAGS) -o $@ $(filter %.c %.o,$^) -lm $$(pkg-config --cflags --libs libevent)

$(BIN)/test_web_laser: tests/test_web_laser.c src/web-laser.c src/web-laser.h src/web-maint.c src/web-maint.h src/web-color.c src/web-color.h src/web-ink.c src/web-ink.h src/ink-native.c src/ink-native.h $(BIN)/job.o
	$(CC) $(CFLAGS) -o $@ $(filter %.c %.o,$^) -lcjson -lssl -lcrypto -lm -lz -pthread $(WEB_LIBS)

$(BIN)/test_ink_native: tests/test_ink_native.c src/ink-native.c src/ink-native.h
	$(CC) $(CFLAGS) -o $@ tests/test_ink_native.c -lssl -lcrypto -lm -lz $$(pkg-config --cflags --libs libpng)

test-web: $(BIN)/test_web_design $(BIN)/test_web_laser $(BIN)/test_ink_native
	./$(BIN)/test_ink_native
	./$(BIN)/test_web_design
	./$(BIN)/test_web_laser

$(BIN)/xtool-web-sim: src/xtool-web.c src/web-design.c src/web-laser.c src/web-live.c src/web-maint.c src/web-color.c src/web-ink.c src/ink-native.c src/web-discover.c src/web-fit.c src/align.c tests/test_web_laser.c $(BIN)/camera.o $(BIN)/job.o $(BIN)/video.o
	$(CC) $(CFLAGS) -DWEB_LASER_SIM_SERVER -o $@ $^ -lcjson -lssl -lcrypto -lturbojpeg -lm -lz -pthread $(VIDEO_LIBS) $(WEB_LIBS)

test: $(BIN)/test_frame $(BIN)/test_job $(BIN)/test_detect $(BIN)/test_align $(BIN)/test_web_fit
	./$(BIN)/test_frame
	./$(BIN)/test_job $(TEST_SVG)
	./$(BIN)/test_detect
	./$(BIN)/test_align
	./$(BIN)/test_web_fit

$(BIN):
	mkdir -p $@

TEST_SVG ?= tests/data/mandala.svg
PREFIX ?= /usr/local
WEB_DATA = $(PREFIX)/share/taller-m2

install-web: web $(BIN)/xtool
	install -Dm755 $(BIN)/xtool-web "$(DESTDIR)$(PREFIX)/libexec/taller-m2/xtool-web"
	install -Dm755 $(BIN)/xtool "$(DESTDIR)$(PREFIX)/bin/xtool"
	install -d "$(DESTDIR)$(WEB_DATA)/web" "$(DESTDIR)$(WEB_DATA)/assets/fonts"
	install -m644 web/*.html web/*.css web/*.js "$(DESTDIR)$(WEB_DATA)/web/"
	install -m644 assets/fonts/* "$(DESTDIR)$(WEB_DATA)/assets/fonts/"
	printf '#!/bin/sh\ncd "%s" || exit 1\nexec "%s/libexec/taller-m2/xtool-web" "$$@"\n' \
		"$(WEB_DATA)" "$(PREFIX)" > $(BIN)/xtool-web.sh
	install -Dm755 $(BIN)/xtool-web.sh "$(DESTDIR)$(PREFIX)/bin/xtool-web"
	sed 's|^ExecStart=.*|ExecStart=$(PREFIX)/bin/xtool-web|' packaging/xtool-web.service > $(BIN)/xtool-web.service
	install -Dm644 $(BIN)/xtool-web.service "$(DESTDIR)$(PREFIX)/lib/systemd/user/xtool-web.service"
	install -Dm644 ../LICENSE "$(DESTDIR)$(PREFIX)/share/licenses/taller-m2/LICENSE"

install: all
	install -Dm755 $(BIN)/xtool-studio $(DESTDIR)$(PREFIX)/libexec/xtool-studio/bin/xtool-studio
	install -Dm755 $(BIN)/xtool $(DESTDIR)$(PREFIX)/bin/xtool
	install -d $(DESTDIR)$(PREFIX)/libexec/xtool-studio/assets/fonts
	install -m644 assets/fonts/* $(DESTDIR)$(PREFIX)/libexec/xtool-studio/assets/fonts/
	printf '#!/bin/sh\nexec "%s/libexec/xtool-studio/bin/xtool-studio" "$$@"\n' "$(PREFIX)" > $(BIN)/xtool-studio.sh
	install -Dm755 $(BIN)/xtool-studio.sh $(DESTDIR)$(PREFIX)/bin/xtool-studio
	install -Dm644 packaging/xtool-studio.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/xtool-studio.svg
	sed 's|^Exec=.*|Exec=$(PREFIX)/bin/xtool-studio --connect 172.25.3.1|; s|^Icon=.*|Icon=xtool-studio|' packaging/xtool-studio.desktop > $(BIN)/xtool-studio.desktop
	install -Dm644 $(BIN)/xtool-studio.desktop $(DESTDIR)$(PREFIX)/share/applications/xtool-studio.desktop

clean:
	rm -rf $(BIN)

.PHONY: all web clean test test-web install install-web
