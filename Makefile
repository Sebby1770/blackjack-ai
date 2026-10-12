# Convenience Makefile for environments without CMake.
#
#   make            build ./blackjack and ./bjtests (via libbjcore.a)
#   make test       build and run the unit tests (alias: make check)
#   make run        build and launch the interactive menu
#   make clean      remove build artefacts
#
# Common switches:
#   make WERROR=1              treat warnings as errors
#   make SANITIZE=1            enable AddressSanitizer + UBSan
#   make SQLITE=on|off|auto    require, disable, or auto-detect SQLite
#   make install PREFIX=/usr   install the binary, library, headers, and docs

CXX       ?= c++
AR        ?= ar
INSTALL   ?= install
CPPFLAGS  ?=
CXXFLAGS  ?= -O2
LDFLAGS   ?=
LDLIBS    ?=
ARFLAGS   := rcs

WERROR    ?= 0
SANITIZE  ?= 0
SQLITE    ?= auto
SQLITE_CFLAGS ?=
SQLITE_LIBS   ?= -lsqlite3

PREFIX    ?= /usr/local
DESTDIR   ?=
BINDIR    ?= $(PREFIX)/bin
LIBDIR    ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
DOCDIR    ?= $(PREFIX)/share/doc/blackjack-ai

BJ_CPPFLAGS := -Iinclude
BJ_CXXFLAGS := -std=c++17 -Wall -Wextra -Wpedantic -pthread
BJ_LDLIBS   := -pthread
DEPFLAGS    := -MMD -MP

ifneq ($(filter 1 on yes true,$(WERROR)),)
    BJ_CXXFLAGS += -Werror
endif

ifneq ($(filter 1 on yes true,$(SANITIZE)),)
    BJ_CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
    BJ_LDFLAGS  += -fsanitize=address,undefined
endif

# Probe with the caller's flags so non-system SQLite installations can be used
# through SQLITE_CFLAGS and SQLITE_LIBS.
SQLITE_PROBE := $(shell printf '\#include <sqlite3.h>\nint main(){sqlite3_libversion();return 0;}' \
    | $(CXX) $(CPPFLAGS) $(BJ_CPPFLAGS) $(SQLITE_CFLAGS) \
      $(CXXFLAGS) $(BJ_CXXFLAGS) -xc++ - $(LDFLAGS) $(SQLITE_LIBS) \
      -o /dev/null 2>/dev/null && echo yes)

ifeq ($(SQLITE),auto)
    SQLITE_ENABLED := $(SQLITE_PROBE)
else ifneq ($(filter on 1 yes true,$(SQLITE)),)
    SQLITE_ENABLED := yes
else ifneq ($(filter off 0 no false,$(SQLITE)),)
    SQLITE_ENABLED :=
else
    $(error SQLITE must be auto, on, or off)
endif

ifeq ($(SQLITE_ENABLED),yes)
    BJ_CPPFLAGS += -DUSE_SQLITE $(SQLITE_CFLAGS)
    BJ_LDLIBS   += $(SQLITE_LIBS)
endif

LIB_SRCS := $(filter-out src/main.cpp,$(wildcard src/*.cpp))
LIB_OBJS := $(LIB_SRCS:.cpp=.o)
APP_OBJS := src/main.o
TEST_OBJS := tests/tests.o
OBJS := $(LIB_OBJS) $(APP_OBJS) $(TEST_OBJS)
DEPS := $(OBJS:.o=.d)
LIBRARY := libbjcore.a

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
.PHONY: all test check run install clean

all: blackjack bjtests

$(LIBRARY): $(LIB_OBJS)
	$(AR) $(ARFLAGS) $@ $^

blackjack: $(APP_OBJS) $(LIBRARY)
	$(CXX) $(LDFLAGS) $(BJ_LDFLAGS) $^ -o $@ $(LDLIBS) $(BJ_LDLIBS)

bjtests: $(TEST_OBJS) $(LIBRARY)
	$(CXX) $(LDFLAGS) $(BJ_LDFLAGS) $^ -o $@ $(LDLIBS) $(BJ_LDLIBS)

%.o: %.cpp
	$(CXX) $(CPPFLAGS) $(BJ_CPPFLAGS) $(CXXFLAGS) $(BJ_CXXFLAGS) $(DEPFLAGS) -c $< -o $@

test check: bjtests
	./bjtests

run: blackjack
	./blackjack

install: blackjack $(LIBRARY)
	$(INSTALL) -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(LIBDIR)"
	$(INSTALL) -d "$(DESTDIR)$(INCLUDEDIR)/blackjack" "$(DESTDIR)$(DOCDIR)"
	$(INSTALL) -m 755 blackjack "$(DESTDIR)$(BINDIR)/blackjack"
	$(INSTALL) -m 644 $(LIBRARY) "$(DESTDIR)$(LIBDIR)/$(LIBRARY)"
	$(INSTALL) -m 644 include/blackjack/*.hpp "$(DESTDIR)$(INCLUDEDIR)/blackjack/"
	$(INSTALL) -m 644 LICENSE README.md "$(DESTDIR)$(DOCDIR)/"

clean:
	$(RM) $(OBJS) $(DEPS) $(LIBRARY) blackjack bjtests

-include $(DEPS)
