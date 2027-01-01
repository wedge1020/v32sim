####################################################################################
#
# v32sim Makefile
#
# directory layout:
#   core/ the console itself (v32core): hardware, CPU, math; also built as a library for v32emu and V32toC
#   src/  C sources of the simulator, plus lexer.l (flex) and parser.y (bison)
#   inc/  headers
#   obj/  build intermediates (.o, .d, and the
#         flex/bison generated lexer.c, parser.c,
#         parser.h)                             [generated]
#   bin/  compiled binary                       [generated]
#
# build requirements: a C compiler, GNU readline, flex, and bison
#
####################################################################################

ARCH    = $(shell uname -m)
OS      = $(shell uname -s)

CC      = cc
TARGET  = v32sim

FLEX    = flex
BISON   = bison
VERSION_STRING = $(shell sed -n 's/^\#define  *VERSION  *"\(.*\)".*/\1/p' inc/version.h)

SRCDIR  = src
INCDIR  = inc
OBJDIR  = obj
BINDIR  = bin

COREDIR = core
DEVDIR  = devices

INC     = -I$(INCDIR) -I$(COREDIR) -I$(OBJDIR)

# Optimization. -O2 and link-time optimization are the default (the simulator is a hot loop spread over several
# files: LTO lets the memory, port and cycle helpers inline into it); 'make LTO=' builds without LTO, 'make OPT=-O3' etc.
# Do NOT add -ffast-math or -march=native: the GPU and the float instructions must give the same last bit as the
# DesktopEmulator on every host (-ffp-contract=off keeps compilers from fusing multiply-adds on hosts that have them).
OPT     ?= -O2
LTO     ?= $(shell for f in -flto=auto -flto; do echo 'int main(void){return 0;}' | $(CC) $$f -x c - -o /dev/null 2>/dev/null && { echo $$f; break; }; done)

CFLAGS  = -Wall --std=gnu18 -funsigned-char -Wno-unused-value $(OPT) $(LTO) -ffp-contract=off
CFLAGS += -Wno-pointer-sign -Wno-main -Wno-int-conversion
CFLAGS += -Wno-unused-but-set-variable
# where `make sysinstall` puts the bundled BIOS, for the default BIOS lookup (src/main.c default_bios())
CFLAGS += -DSTUB_BIOS_SYSTEM='"$(VROOT)/v32sim/bios/StubBios.v32"'

# generated flex/bison sources are not ours to keep warning-free
GENFLAGS = -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter -Wno-implicit-fallthrough

# GNU readline; Linux wants libhistory separate, macOS/BSD bundle it inside readline
OS      ?= $(shell uname -s)
LIBS     = -lreadline -lm
ifeq ($(OS),Linux)
    LIBS += -lhistory
endif
# no GNU readline at all (a system whose headers cannot be installed, e.g. Haiku's CI image): make NO_READLINE=1
# reads the commands plainly from standard input: no line editing and no history, everything else the same
ifneq ($(strip $(NO_READLINE)),)
    CFLAGS += -DV32_NO_READLINE
    LIBS    = -lm
endif

# a readline outside the compiler's default search path (macOS: the system "readline" is libedit; Homebrew's keg-only GNU
# readline is the one to use): make READLINE_PREFIX=$(brew --prefix readline)
ifneq ($(strip $(READLINE_PREFIX)),)
    INC  += -I$(READLINE_PREFIX)/include
    LIBS := -L$(READLINE_PREFIX)/lib $(LIBS)
endif
# or name the flags yourself (Haiku: READLINE_INC=-I/system/develop/headers/3rdparty): make READLINE_INC=-I... READLINE_LIB=-L...
INC  += $(READLINE_INC)
LIBS := $(READLINE_LIB) $(LIBS)
# Haiku has the sockets (devices/hostio.c: v32dev's server) in a library of their own
ifeq ($(shell uname -s),Haiku)
    LIBS += -lnetwork
endif

####################################################################################
#
# file sets
#
####################################################################################

SRC     = $(wildcard $(SRCDIR)/*.c)
# files that moved out of src/ and are still there when a newer v32sim was unpacked over an older one
MOVED   = $(wildcard $(addprefix $(SRCDIR)/,gamepad.c gpu.c ioports.c load.c memc.c memory.c register.c resources.c spu.c \
	    update_sys.c word.c devhost.c v32mouse.c))
ifneq ($(MOVED),)
$(error these files are in core/ or devices/ now, and the old copies must go: git rm $(MOVED)    (or: rm -f $(MOVED)))
endif
GENSRC  = $(OBJDIR)/lexer.c $(OBJDIR)/parser.c $(OBJDIR)/asm_lexer.c $(OBJDIR)/asm_parser.c
GENHDR  = $(OBJDIR)/parser.h $(OBJDIR)/asm_parser.h
# the parts of core/ the simulator uses: its own CPU is in decode.c, its hooks are its tools
CORESRC = $(filter-out $(addprefix $(COREDIR)/,hooks_none.c cpu.c v32core.c),$(wildcard $(COREDIR)/*.c))
DEVSRC  = $(wildcard $(DEVDIR)/*.c)
OBJ     = $(patsubst $(DEVDIR)/%.c,$(OBJDIR)/dev_%.o,$(DEVSRC)) $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(SRC)) $(patsubst $(COREDIR)/%.c,$(OBJDIR)/core_%.o,$(CORESRC)) $(GENSRC:.c=.o)
DEPS    = $(OBJ:.o=.d)
BIN     = $(BINDIR)/$(TARGET)

####################################################################################
#
# targets
#
####################################################################################

all: $(BIN) $(BINDIR)/v32pack

# compresses cartridges, and gives them back (docs/PACKED-ROM.md); needs only the C library
$(BINDIR)/v32pack: tools/v32pack.c $(COREDIR)/pack.c $(COREDIR)/vorbis.c $(COREDIR)/v32pack.h $(INCDIR)/version.h | $(BINDIR)
	$(CC) -Wall --std=gnu18 -funsigned-char $(OPT) -I$(INCDIR) -I$(COREDIR) -ffp-contract=off -Itools tools/v32pack.c $(COREDIR)/pack.c $(COREDIR)/vorbis.c -o $@ -lm

$(BIN): $(OBJ) | $(BINDIR)
	$(CC) $(CFLAGS) $(INC) $(OBJ) -o $@ $(LIBS)

$(OBJDIR)/%.o: $(SRCDIR)/%.c $(GENHDR) | $(OBJDIR)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(OBJDIR)/dev_%.o: $(DEVDIR)/%.c | $(OBJDIR)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

$(OBJDIR)/core_%.o: $(COREDIR)/%.c | $(OBJDIR)
	$(CC) $(CFLAGS) $(INC) -MMD -MP -c $< -o $@

# without flex and bison (tools/build-nogen.sh's situation) the checked-in output in gen/ is used
HAVE_GEN_TOOLS := $(shell command -v $(FLEX) >/dev/null 2>&1 && command -v $(BISON) >/dev/null 2>&1 && echo yes)

ifneq ($(HAVE_GEN_TOOLS),yes)
$(GENSRC) $(GENHDR): | $(OBJDIR)
	cp gen/$(notdir $@) $@
else
# command grammar: bison writes parser.c and parser.h, flex writes lexer.c (which
# includes parser.h for the token numbers)
$(OBJDIR)/parser.c: $(SRCDIR)/parser.y | $(OBJDIR)
	$(BISON) --defines=$(OBJDIR)/parser.h -o $@ $<

$(OBJDIR)/parser.h: $(OBJDIR)/parser.c ;

$(OBJDIR)/lexer.c: $(SRCDIR)/lexer.l $(GENHDR) | $(OBJDIR)
	$(FLEX) -o $@ $<

# live assembler: a second scanner/grammar pair, generated with the prefix 'asm'
$(OBJDIR)/asm_parser.c: $(SRCDIR)/asm_parser.y | $(OBJDIR)
	$(BISON) -p asm --defines=$(OBJDIR)/asm_parser.h -o $@ $<

$(OBJDIR)/asm_parser.h: $(OBJDIR)/asm_parser.c ;

$(OBJDIR)/asm_lexer.c: $(SRCDIR)/asm_lexer.l $(OBJDIR)/asm_parser.h | $(OBJDIR)
	$(FLEX) -P asm -o $@ $<
endif

$(OBJDIR)/parser.o $(OBJDIR)/lexer.o $(OBJDIR)/asm_parser.o $(OBJDIR)/asm_lexer.o: $(OBJDIR)/%.o: $(OBJDIR)/%.c
	$(CC) $(CFLAGS) $(GENFLAGS) $(INC) -MMD -MP -c $< -o $@

$(OBJDIR) $(BINDIR):
	mkdir -p $@

# the core as a library, for programs that use core/v32core.h (v32emu, V32toC): make core [CC=...] [LIBDIR=dir]
#   link with -I$(COREDIR) and LIBDIR/libv32core.a. Hooks (core/hooks.h) the program does not define come from
#   hooks_none.c, one object per group. Not built with LTO, so that any compiler can link it.
# libv32devices.a, made with it, has the keyboard, mouse, storage and serial devices (devices/; inc/v32io.h, inc/devhost.h).
#   Link it before libv32core.a; a program that calls none of it gets none of it.
LIBDIR  ?= $(OBJDIR)/lib
AR      ?= ar
HOOKGROUPS = out host perf turbo trace gputrace shots pad audio time state v32io devhost
LIBOBJ  = $(patsubst $(COREDIR)/%.c,$(LIBDIR)/%.o,$(CORESRC) $(COREDIR)/cpu.c $(COREDIR)/v32core.c) $(HOOKGROUPS:%=$(LIBDIR)/none_%.o)
LIBFLAGS = -include $(CURDIR)/$(INCDIR)/simout.h -w --std=gnu18 -funsigned-char $(OPT) -ffp-contract=off -fwrapv -fno-strict-aliasing $(CORE_CFLAGS)
DEVOBJ  = $(patsubst $(DEVDIR)/%.c,$(LIBDIR)/dev_%.o,$(DEVSRC))
# libv32debug.a is the simulator's debugger for such a program (inc/v32debug.h): src/ without what is about being a program
#   in a terminal. It comes before the other two.
DBGSRC  = $(filter-out $(addprefix $(SRCDIR)/,main.c args.c pace.c v32io.c signal.c),$(SRC)) $(GENSRC)
DBGOBJ  = $(patsubst %.c,$(LIBDIR)/dbg_%.o,$(notdir $(DBGSRC)))
DBGFLAGS = -DV32_DEBUGLIB -DV32_NO_READLINE -DYY_NO_UNISTD_H -I$(OBJDIR)
vpath %.c $(SRCDIR) $(OBJDIR)
$(LIBDIR)/dbg_%.o: %.c $(GENHDR) $(wildcard $(COREDIR)/*.h $(INCDIR)/*.h) | $(LIBDIR)
	$(CC) $(LIBFLAGS) $(DBGFLAGS) -I$(INCDIR) -I$(COREDIR) -c $< -o $@
# the generated sources (lexer.c, parser.c, ...) by their full path: GNU make 3.81, the make of macOS,
# finds no obj/lexer.c through vpath before it has been made ("No rule to make target .../dbg_lexer.o")
DBGGEN  = $(patsubst $(OBJDIR)/%.c,$(LIBDIR)/dbg_%.o,$(GENSRC))
$(DBGGEN): $(LIBDIR)/dbg_%.o: $(OBJDIR)/%.c $(GENHDR) $(wildcard $(COREDIR)/*.h $(INCDIR)/*.h) | $(LIBDIR)
	$(CC) $(LIBFLAGS) $(DBGFLAGS) -I$(INCDIR) -I$(COREDIR) -c $< -o $@
$(LIBDIR)/libv32debug.a: $(DBGOBJ)
	rm -f $@ && $(AR) rcs $@ $(DBGOBJ)
core: $(LIBDIR)/libv32core.a $(LIBDIR)/libv32devices.a $(LIBDIR)/libv32debug.a
$(LIBDIR)/libv32devices.a: $(DEVOBJ)
	rm -f $@ && $(AR) rcs $@ $(DEVOBJ)
$(LIBDIR)/libv32core.a: $(LIBOBJ)
	rm -f $@ && $(AR) rcs $@ $(LIBOBJ)
$(LIBDIR)/dev_%.o: $(DEVDIR)/%.c $(wildcard $(DEVDIR)/*.h $(COREDIR)/*.h $(INCDIR)/*.h) | $(LIBDIR)
	$(CC) $(LIBFLAGS) -I$(INCDIR) -I$(COREDIR) -c $< -o $@
$(LIBDIR)/%.o: $(COREDIR)/%.c $(wildcard $(COREDIR)/*.h $(INCDIR)/*.h) | $(LIBDIR)
	$(CC) $(LIBFLAGS) -I$(INCDIR) -I$(COREDIR) -c $< -o $@
$(LIBDIR)/none_%.o: $(COREDIR)/hooks_none.c $(wildcard $(COREDIR)/*.h $(INCDIR)/*.h) | $(LIBDIR)
	$(CC) $(LIBFLAGS) -DHOOKS_$* -I$(INCDIR) -I$(COREDIR) -c $< -o $@
$(LIBDIR):
	mkdir -p $@

# development build; object files are not rebuilt on flag changes, so run
# 'make clean' when switching between this, 'asan', and the default build
debug: CFLAGS += -DDEBUG -g -O0 -fno-lto
debug: $(BIN)

# sanitizer build (ASan + UBSan) for hunting memory errors
asan: CFLAGS += -g -O1 -fno-lto -fsanitize=address,undefined -fno-omit-frame-pointer
asan: $(BIN)

# refresh gen/, the flex/bison output that tools/build-nogen.sh (and the bootstrap archives of v32nix and V32DOS) build from
# without needing flex or bison: run after editing a .l or .y file, and commit gen/
gen: $(GENSRC) $(GENHDR)
	@mkdir -p gen && cp $(GENSRC) $(GENHDR) gen/ && echo "refreshed gen/"

# the tools that need the stock console logic: make oracle COMPUTERSOFTWARE=path/to/checkout
oracle:
	@test -n "$(COMPUTERSOFTWARE)" || { echo "make oracle COMPUTERSOFTWARE=<ComputerSoftware checkout>"; exit 2; }
	tools/oracle/build.sh "$(COMPUTERSOFTWARE)" tools/oracle/bin

# every suite from one toolchain dir: make check TC=DIR [V32IO=DIR] [SRCMARK=FILE]
check: $(BIN)
	@test -n "$(TC)" || { echo "make check TC=<toolchain dir> [V32IO=<v32io project>] [SRCMARK=v32srcmark.py]"; exit 2; }
	tools/v32sim-check.sh "$(TC)" $(if $(V32IO),--v32io "$(V32IO)") $(if $(SRCMARK),--srcmark "$(SRCMARK)")

# tests that need no toolchain (the cartridges are written by tests/kbd_probe.py): v32kbd delivery and --kbd-sync, --warn-halt, regex: patterns;
# the command line, help texts and exit statuses (run_cli_tests.sh); the built-in v32dev server: V32DEV_SERVER/V32DEV_CHn, serial:tcp,
# SPEC parsing, `dev format` types (run_v32dev_server_tests.sh); the bundled BIOS bios/StubBios.v32 (run_stubbios_tests.sh); frames that miss WAIT are shown as the tick left them (run_present_tests.sh); V32TRACE `inputclock` and the `load:` line (run_v32trace_clock.sh, needs an assembler, else skipped); V32TRACE
# --v32trace-continue / meta `skiptrap` (run_v32trace_continue.sh, no toolchain needed)
# The scripts are bash scripts, run as `$(TESTSH) script` so that a host without /bin/bash (OpenBSD, Haiku: bash is a package) works
# once bash is installed, and they call timeout(1), which macOS and the BSDs lack: tests/shim/ holds a stand-in that goes on the
# PATH only when no timeout is found. make test TESTSH=/path/to/bash picks another bash.
TESTSH ?= bash
TESTENV = if ! command -v timeout >/dev/null 2>&1; then PATH="$(CURDIR)/tests/shim:$$PATH"; export PATH; fi
test: $(BIN) $(BINDIR)/v32pack
	@$(TESTENV); set -e; for t in kbd_sync_tests cli_tests stubbios_tests present_tests v32trace_clock v32trace_continue v32dev_server_tests tty_speed_tests pack_tests; do \
	    echo "$(TESTSH) tests/run_$$t.sh"; $(TESTSH) tests/run_$$t.sh; done

# tests of the consolidated tools (needs V32TC, V32BIOS; ORACLE for the comparisons with the stock console logic)
test-harness: $(BIN)
	tests/run_harness_tests.sh

# make version            stamp the version in inc/version.h into TODO.md and every man page .TH line
# make version VERSION=x  write x into inc/version.h first, then stamp it the same way (V=x is the old spelling)
#                         that exists (man/v32sim.1, .es.1, .fr.1: the version, and the month in the page's language, spelled
#                         out here rather than through locales, which may not be installed). These are the only places the
#                         version is written. A VERSION= given with the same value changes nothing but the month of the man pages.
# Portable between GNU and BSD/macOS tools: no `sed -i` (BSD sed takes the script as the backup suffix).
MONTH_N  := $(shell date +%m | sed 's/^0//')
YEAR     := $(shell date +%Y)
MONTHS_EN = January February March April May June July August September October November December
MONTHS_ES = enero febrero marzo abril mayo junio julio agosto septiembre octubre noviembre diciembre
# (accented French months are written as groff \[uXXXX] escapes: the French page is pure ASCII, like the Spanish one)
MONTHS_FR = janvier f\\[u00E9]vrier mars avril mai juin juillet ao\\[u00FB]t septembre octobre novembre d\\[u00E9]cembre
MONTH_en := $(word $(MONTH_N),$(MONTHS_EN)) $(YEAR)
MONTH_es := $(word $(MONTH_N),$(MONTHS_ES)) de $(YEAR)
MONTH_fr := $(word $(MONTH_N),$(MONTHS_FR)) $(YEAR)
# V=x is an older spelling of VERSION=x
# With neither, `make version` stamps the version inc/version.h already has.
NEWVER := $(if $(filter command line,$(origin VERSION)),$(VERSION),$(if $(filter command line,$(origin V)),$(V),$(VERSION_STRING)))
ifneq ($(strip $(NEWVER)),)
version:
	@case '$(NEWVER)' in ''|*[!A-Za-z0-9._+-]*) echo "make version: '$(NEWVER)' is not a valid version (letters, digits and . _ + - only)" >&2; exit 1 ;; esac
	@sed 's/^\(\#define  *VERSION  *\)"[^"]*"/\1"$(NEWVER)"/' inc/version.h > inc/version.h.tmp && mv inc/version.h.tmp inc/version.h
	@sed 's/^\(Status as of version `\)[^`]*`/\1$(NEWVER)`/' TODO.md > TODO.md.tmp && mv TODO.md.tmp TODO.md
	@for l in en es fr; do \
		f=man/$(TARGET).$$l.1; [ $$l = en ] && f=man/$(TARGET).1; \
		[ -f $$f ] || continue; \
		case $$l in en) m='$(MONTH_en)' ;; es) m='$(MONTH_es)' ;; fr) m='$(MONTH_fr)' ;; esac; \
		sed "s/^\.TH V32SIM 1 \"[^\"]*\" \"v32sim [^\"]*\"/.TH V32SIM 1 \"$$m\" \"v32sim $(NEWVER)\"/" $$f > $$f.tmp && mv $$f.tmp $$f; \
	done
	@echo "$(TARGET) $(NEWVER)"
else
version:
	@echo "$(TARGET) $(VERSION_STRING)"
endif

# install: the binary to ~/bin/bin.$(ARCH) or ~/bin, and the helper tools (v32sim-peek.sh, v32sim-golden.sh,
# v32sim-session.py, oracle/, ... : what the other projects call through $V32SIM_HOME/tools) to $(USRLIB)/tools
# (~/.local/lib/v32sim/tools, as v32cc's `make install` uses ~/.local/lib/v32cc).
# sysinstall: the binary to $(PREFIX)/bin and the tools to $(VROOT)/v32sim/tools (/usr/local/Vircon32/v32tools/v32sim/tools:
# the Vircon32 tools tree v32cc and v32cxx install into). DESTDIR for packaging. The tools find the binary beside
# themselves (../bin/v32sim, in a checkout), then on $PATH.
# Both remove what an older v32sim installed in share/v32sim (~/share/v32sim, $(PREFIX)/share/v32sim).
# Both also install the manual page (see MANPAGE above), gzipped, as v32sim.1.gz: to $(MANDIR) (sysinstall) or, for the per-user
# install, to $(USRMAN) (~/.local/share/man/man1, found by man-db when ~/.local/bin is on $PATH, from which it derives
# ~/.local/share/man; otherwise add it to MANPATH). It goes beside the helper tools in ~/.local, not into ~/bin, which holds only the binary.
PREFIX ?= /usr/local
VROOT  ?= $(PREFIX)/Vircon32/v32tools
USRLIB ?= $(HOME)/.local/lib/v32sim
MANDIR ?= $(PREFIX)/share/man/man1
USRMAN ?= $(HOME)/.local/share/man/man1

# The manual page. DEST_LANG=en, es or fr installs man/v32sim.$(DEST_LANG).1 as v32sim.1, so `man v32sim` shows it (the
# English page if that translation does not exist yet); unset or DEST_LANG=all installs the English page, man/v32sim.1.
# The page is installed gzipped (gzip -9cn: no name or time stamp, so the file is reproducible) as v32sim.1.gz.
LANGS     = en es fr
DOC_LANG := $(if $(strip $(DEST_LANG)),$(strip $(DEST_LANG)),all)
ifeq ($(filter $(DOC_LANG),all $(LANGS)),)
$(error DEST_LANG must be one of: $(LANGS) or all (got '$(DEST_LANG)'))
endif
ifneq ($(wildcard man/$(TARGET).$(DOC_LANG).1),)
MANPAGE   = man/$(TARGET).$(DOC_LANG).1
else
MANPAGE   = man/$(TARGET).1
endif

install: $(BIN) $(BINDIR)/v32pack
	@if [ -d ~/bin/bin.$(ARCH) ]; then \
		echo "Installing $(TARGET) to ~/bin/bin.$(ARCH)/"; \
		install -m 755 $(BIN) $(BINDIR)/v32pack ~/bin/bin.$(ARCH)/; \
	else \
		echo "Installing $(TARGET) to ~/bin/"; \
		mkdir -p ~/bin && install -m 755 $(BIN) $(BINDIR)/v32pack ~/bin/; \
	fi
	@echo "Installing the manual page to $(USRMAN)"; mkdir -p $(USRMAN) && rm -f $(USRMAN)/$(TARGET).1 && \
		gzip -9cn $(MANPAGE) > $(USRMAN)/$(TARGET).1.gz && chmod 644 $(USRMAN)/$(TARGET).1.gz
	@echo "Installing the tools to $(USRLIB)/tools"; rm -rf $(USRLIB)/tools ~/share/v32sim; mkdir -p $(USRLIB) && \
		cp -R tools $(USRLIB)/ && find $(USRLIB)/tools -type f -name '*.o' -delete && cp inc/portable.h $(USRLIB)/tools/oracle/
	@echo "Installing the bundled BIOS to $(USRLIB)/bios"; mkdir -p $(USRLIB)/bios && \
		install -m 644 bios/StubBios.v32 bios/StubBios.vbin.debug $(USRLIB)/bios/

uninstall:
	rm -f ~/bin/bin.$(ARCH)/$(TARGET) ~/bin/$(TARGET) ~/bin/bin.$(ARCH)/v32pack ~/bin/v32pack $(USRMAN)/$(TARGET).1 $(USRMAN)/$(TARGET).1.gz; rm -rf $(USRLIB) ~/share/v32sim

sysinstall: $(BIN) $(BINDIR)/v32pack
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(VROOT)/v32sim $(DESTDIR)$(MANDIR)
	install -m 755 $(BIN) $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	install -m 755 $(BINDIR)/v32pack $(DESTDIR)$(PREFIX)/bin/v32pack
	rm -f $(DESTDIR)$(MANDIR)/$(TARGET).1 $(DESTDIR)$(MANDIR)/$(TARGET).1.gz
	gzip -9cn $(MANPAGE) > $(DESTDIR)$(MANDIR)/$(TARGET).1.gz
	chmod 644 $(DESTDIR)$(MANDIR)/$(TARGET).1.gz
	rm -rf $(DESTDIR)$(VROOT)/v32sim/tools $(DESTDIR)$(PREFIX)/share/v32sim
	cp -R tools $(DESTDIR)$(VROOT)/v32sim/ && find $(DESTDIR)$(VROOT)/v32sim/tools -type f -name '*.o' -delete && \
		cp inc/portable.h $(DESTDIR)$(VROOT)/v32sim/tools/oracle/
	install -d $(DESTDIR)$(VROOT)/v32sim/bios && install -m 644 bios/StubBios.v32 bios/StubBios.vbin.debug $(DESTDIR)$(VROOT)/v32sim/bios/
	@echo "Installed $(TARGET) to $(PREFIX)/bin, its manual page ($(MANPAGE), gzipped) to $(MANDIR) and the tools to $(VROOT)/v32sim/tools"
ifneq ($(filter es fr,$(DOC_LANG)),)
ifeq ($(MANPAGE),man/$(TARGET).1)
	@echo "(there is no man/$(TARGET).$(DOC_LANG).1 yet: the manual page is the English one)"
endif
endif

sysuninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(TARGET) $(DESTDIR)$(PREFIX)/bin/v32pack $(DESTDIR)$(MANDIR)/$(TARGET).1 $(DESTDIR)$(MANDIR)/$(TARGET).1.gz; rm -rf $(DESTDIR)$(VROOT)/v32sim $(DESTDIR)$(PREFIX)/share/v32sim

# the archive carries the date of the version: ../v32sim-project-YYYYMMDD.zip; it holds everything in the project directory
# (src, inc, docs, man, tools, tests, ..., and the dotfiles `*` would skip: .github, .gitignore, .gitattributes)
ARCHIVE = ../v32sim-project-$(shell echo $(VERSION_STRING) | cut -c1-8).zip

# make release-build: this system's release zip, as the release workflow makes it, tried out; into build/dist. It builds a copy of the sources, so
# bin/ stays as it is. make release-upload: into that release on GitHub, with its checksum (needs gh). For when GitHub has no Mac, for example; on a
# Mac, MAC_ARCH=x86_64 or arm64 is the other kind. See scripts/release-build.sh and scripts/release-upload.sh
.PHONY: release-build release-upload keep-release
release-build:
	@MAKE="$(MAKE)" sh scripts/release-build.sh
release-upload:
	@sh scripts/release-upload.sh $(FILES)
# for make archive: this version's release zips go beside the archive, before `make clean` deletes them
keep-release: | $(filter release-build,$(MAKECMDGOALS))
	@for z in build/dist/v32sim-$(VERSION_STRING)-*.zip; do \
	    [ -f "$$z" ] || continue; n=$${z##*/}; \
	    cp -p "$$z" "../$$n.part" && mv -f "../$$n.part" "../$$n" || exit 1; echo "copied ../$$n"; \
	done

archive: keep-release
	@$(MAKE) --no-print-directory clean
	@rm -f $(ARCHIVE)
	@zip -r $(ARCHIVE) * $(wildcard .github .gitignore .gitattributes) -x '*.zip' '*.patch' 'obj/*' 'build/*' 'bin/v32sim' 'bin/v32pack' 'dist/*' 'tools/oracle/bin/*'

# make dist [DIST_OS=linux DIST_ARCH=x86_64]: a release zip, v32sim-<version>-<os>-<arch>.zip, laid out for unpacking into
# <Program Files>/Vircon32/v32tools (or /usr/local/Vircon32/v32tools), like the other v32 tools:
#     v32sim                       the binary (stripped by the release workflow), at the top
#     LICENSE
#     docs/v32sim/README*.md       every language, with docs/ beside them so their links work
#     docs/v32sim/docs/USAGE*.md
#     docs/v32sim/v32sim*.1        the manual pages (English, Spanish, French)
#     tools/v32sim/                the helper scripts; they find the binary through $V32SIM or $PATH
# It packages what is built (run `make` first); needs zip. The staging directory is dist/.
DIST_OS   ?= $(shell uname -s | tr 'A-Z' 'a-z' | sed 's/^darwin$$/macos/')
DIST_ARCH ?= $(shell uname -m | sed 's/^aarch64$$/arm64/;s/^amd64$$/x86_64/')
DISTZIP    = $(TARGET)-$(VERSION_STRING)-$(DIST_OS)-$(DIST_ARCH).zip

dist: $(BIN) $(BINDIR)/v32pack
	@test -n "$(VERSION_STRING)" || { echo "dist: no VERSION in inc/version.h"; exit 1; }
	rm -rf dist $(DISTZIP)
	mkdir -p dist/docs/$(TARGET)/docs dist/tools
	cp $(BIN) dist/$(TARGET)
	cp $(BINDIR)/v32pack dist/v32pack
	cp bios/StubBios.v32 bios/StubBios.vbin.debug dist/
	cp README*.md dist/docs/$(TARGET)/
	if [ -f LICENSE ]; then cp LICENSE dist/; fi
	cp docs/USAGE*.md dist/docs/$(TARGET)/docs/
	cp man/*.1 dist/docs/$(TARGET)/
	cp -R tools dist/tools/$(TARGET) && rm -rf dist/tools/$(TARGET)/oracle/bin && find dist/tools -type f -name '*.o' -delete && \
		cp inc/portable.h dist/tools/$(TARGET)/oracle/
	cd dist && zip -qr ../$(DISTZIP) .
	rm -rf dist
	@echo "built $(DISTZIP)"

clean:
	@rm -vf .*.sw[op] *.save* *~ errors *.patch *.zip ../v32sim-project.zip ../v32sim-project-[0-9]*.zip
	@rm -vf $(DEPS) $(GENSRC) $(GENHDR) $(BINDIR)/$(TARGET) $(BINDIR)/v32pack
	@rm -rf $(OBJDIR) dist build/release build/dist

.PHONY: all core debug asan gen oracle check test test-harness version dist install uninstall sysinstall sysuninstall clean archive

-include $(DEPS)

