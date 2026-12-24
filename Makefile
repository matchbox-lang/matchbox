# Build flags
CPPFLAGS += -I$(INCLUDE_DIR) -I$(SRC_DIR)
CFLAGS += -Wall -Wextra
LDFLAGS ?=
LDLIBS += -lm

# Paths and sources
BUILD_DIR ?= build
INCLUDE_DIR := include
SRC_DIR := src
EXE := $(BUILD_DIR)/matchbox.exe
LIBRARY := $(BUILD_DIR)/libmatchbox.a

# Recursive source discovery
SOURCE_ENTRIES = $(wildcard $1/*)
FIND_FILES = $(wildcard $1/*.$2) $(foreach entry,$(SOURCE_ENTRIES),$(call FIND_FILES,$(entry),$2))

SRCS := $(call FIND_FILES,$(SRC_DIR),c)
SRCS := $(sort $(SRCS))
LIBRARY_SRCS := $(filter-out $(SRC_DIR)/main.c $(SRC_DIR)/cli/%.c,$(SRCS))

# Standard library
STD_SOURCES := $(sort $(call FIND_FILES,std,mb))
STD_FILES := $(addprefix $(BUILD_DIR)/,$(STD_SOURCES))
STALE_FILES := $(filter-out $(STD_FILES),$(call FIND_FILES,$(BUILD_DIR)/std,mb))

# Build options
LTO_FLAGS ?= -flto=auto
DEBUG_CFLAGS := $(CFLAGS) -O0 -g
RELEASE_CFLAGS := $(CFLAGS) -Os $(LTO_FLAGS) -ffunction-sections -fdata-sections
RELEASE_LDFLAGS := $(LDFLAGS) -Os $(LTO_FLAGS) -Wl,--gc-sections -s

DEBUG_OBJ_DIR := $(BUILD_DIR)/debug
DEBUG_OBJECTS := $(patsubst $(SRC_DIR)/%.c, $(DEBUG_OBJ_DIR)/%.o, $(SRCS))
DEBUG_OBJ_DIRS := $(dir $(DEBUG_OBJECTS))
DEBUG_DEPS := $(DEBUG_OBJECTS:.o=.d)

RELEASE_OBJ_DIR := $(BUILD_DIR)/release
RELEASE_OBJECTS := $(patsubst $(SRC_DIR)/%.c, $(RELEASE_OBJ_DIR)/%.o, $(SRCS))
RELEASE_OBJ_DIRS := $(dir $(RELEASE_OBJECTS))
RELEASE_DEPS := $(RELEASE_OBJECTS:.o=.d)

DEBUG_LIBRARY_OBJ_DIR := $(BUILD_DIR)/lib-debug
DEBUG_LIBRARY_OBJECTS := $(patsubst $(SRC_DIR)/%.c,$(DEBUG_LIBRARY_OBJ_DIR)/%.o,$(LIBRARY_SRCS))
DEBUG_LIBRARY_OBJ_DIRS := $(dir $(DEBUG_LIBRARY_OBJECTS))
DEBUG_LIBRARY_DEPS := $(DEBUG_LIBRARY_OBJECTS:.o=.d)

RELEASE_LIBRARY_OBJ_DIR := $(BUILD_DIR)/lib-release
RELEASE_LIBRARY_OBJECTS := $(patsubst $(SRC_DIR)/%.c,$(RELEASE_LIBRARY_OBJ_DIR)/%.o,$(LIBRARY_SRCS))
RELEASE_LIBRARY_OBJ_DIRS := $(dir $(RELEASE_LIBRARY_OBJECTS))
RELEASE_LIBRARY_DEPS := $(RELEASE_LIBRARY_OBJECTS:.o=.d)

OBJ_DIRS := $(DEBUG_OBJ_DIRS) $(RELEASE_OBJ_DIRS) $(DEBUG_LIBRARY_OBJ_DIRS) $(RELEASE_LIBRARY_OBJ_DIRS)
OBJ_DIRS := $(sort $(OBJ_DIRS))

# Build targets
all: debug

lib: lib-debug

debug: $(DEBUG_OBJECTS) | $(BUILD_DIR) std
	$(CC) $(LDFLAGS) $^ -o $(EXE) $(LDLIBS)

release: $(RELEASE_OBJECTS) | $(BUILD_DIR) std
	$(CC) $(RELEASE_LDFLAGS) $^ -o $(EXE) $(LDLIBS)

lib-debug: $(DEBUG_LIBRARY_OBJECTS) | $(BUILD_DIR) std
	$(AR) rcs $(LIBRARY) $^

lib-release: $(RELEASE_LIBRARY_OBJECTS) | $(BUILD_DIR) std
	$(AR) rcs $(LIBRARY) $^

std: $(STD_FILES)
ifneq ($(strip $(STALE_FILES)),)
	$(RM) -- $(STALE_FILES)
endif

$(BUILD_DIR)/std/%.mb: std/%.mb
	mkdir -p "$(@D)"
	cp "$<" "$@"

dist: release
	$(RM) -r -- dist
	mkdir -p dist
	cp "$(EXE)" dist/
	cp --parents $(STD_SOURCES) dist/

dist-lib: lib-release
	$(RM) -r -- dist-lib
	mkdir -p dist-lib/include dist-lib/lib
	cp "$(INCLUDE_DIR)/matchbox.h" dist-lib/include/
	cp "$(LIBRARY)" dist-lib/lib/
	cp --parents $(STD_SOURCES) dist-lib/

# Object compilation
$(DEBUG_OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(DEBUG_OBJ_DIRS)
	$(CC) $(CPPFLAGS) $(DEBUG_CFLAGS) -MMD -MP -c $< -o $@

$(RELEASE_OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(RELEASE_OBJ_DIRS)
	$(CC) $(CPPFLAGS) $(RELEASE_CFLAGS) -MMD -MP -c $< -o $@

$(DEBUG_LIBRARY_OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(DEBUG_LIBRARY_OBJ_DIRS)
	$(CC) $(CPPFLAGS) $(DEBUG_CFLAGS) -MMD -MP -c $< -o $@

$(RELEASE_LIBRARY_OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(RELEASE_LIBRARY_OBJ_DIRS)
	$(CC) $(CPPFLAGS) $(RELEASE_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_DIR) $(OBJ_DIRS):
	mkdir -p "$@"

clean:
	$(RM) -r -- "$(BUILD_DIR)" dist dist-lib

.PHONY: all clean debug dist dist-lib release std lib lib-debug lib-release

-include $(DEBUG_DEPS) $(RELEASE_DEPS) $(DEBUG_LIBRARY_DEPS) $(RELEASE_LIBRARY_DEPS)
