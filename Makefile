# =========================================
# Severys Adaptive Makefile (Clang, C23)
# Generates compile_commands.json with absolute include paths
# =========================================

CC        := clang
BUILD_DIR := Build
TARGET    := severysc
SRC_DIR   := Source
INC_DIR   := Includes

# Defaults
OS    ?= $(shell uname | tr '[:upper:]' '[:lower:]')
ARCH  ?= native
MODE  ?= dev
FLAGS ?=

# Compiler base flags
CFLAGS := -Wall -Wextra -std=c23 -I$(abspath $(INC_DIR))

# === Source discovery ===
LIB_SRC := $(shell find $(SRC_DIR) -type f -name '*.c')

MAIN_C := $(wildcard Main.c)
ifeq ($(MAIN_C),)
  MAIN_C := $(shell find Main -type f -iname "*.c" | grep -i "/$(OS).c$$" | head -n 1)
endif
ifeq ($(MAIN_C),)
  $(error No Main.c or Main/$(OS).c found! (case-insensitive search))
endif

ALL_SRC   := $(LIB_SRC) $(MAIN_C)
OBJ_FILES := $(patsubst %.c,$(BUILD_DIR)/%.o,$(ALL_SRC))

# === Mode flags ===
ifeq ($(MODE),release)
  CFLAGS += -O2 -DNDEBUG
else
  CFLAGS += -g -DDEBUG
endif

# === OS/ARCH defines ===
OS_DEF := $(shell echo $(OS) | tr '[:lower:]' '[:upper:]')
CFLAGS += -D$(OS_DEF)

ifeq ($(ARCH),x86_64)
  CFLAGS += -DX86_64
else ifeq ($(ARCH),arm64)
  CFLAGS += -DARM64
else ifeq ($(ARCH),native)
  CFLAGS += -DNATIVE
endif

# Custom comma-separated FLAGS
ifneq ($(strip $(FLAGS)),)
  CFLAGS += $(addprefix -D,$(subst ,, ,$(FLAGS)))
endif

# Linker flags
ifeq ($(OS),windows)
  LDFLAGS += -lws2_32
endif

# Map OS+ARCH to Clang triple
TRIPLE :=
ifeq ($(ARCH),native)
  HOST_ARCH := $(shell uname -m)
  ifeq ($(OS),linux)
    ifeq ($(HOST_ARCH),x86_64)
      TRIPLE := x86_64-unknown-linux-gnu
    else ifeq ($(HOST_ARCH),aarch64)
      TRIPLE := aarch64-unknown-linux-gnu
    endif
  else ifeq ($(OS),darwin)
    ifeq ($(HOST_ARCH),x86_64)
      TRIPLE := x86_64-apple-darwin
    else ifeq ($(HOST_ARCH),arm64)
      TRIPLE := arm64-apple-darwin
    endif
  else ifeq ($(OS),windows)
    ifeq ($(HOST_ARCH),x86_64)
      TRIPLE := x86_64-pc-windows-gnu
    else ifeq ($(HOST_ARCH),aarch64)
      TRIPLE := aarch64-pc-windows-gnu
    endif
  endif
endif

# Hash of source/header structure
SRC_HASH := $(shell find $(SRC_DIR) $(INC_DIR) Main* -type f \( -name '*.c' -o -name '*.h' \) 2>/dev/null | sort | xargs cat 2>/dev/null | md5sum | cut -d' ' -f1)

# =========================================
# Targets
# =========================================
.PHONY: all dev release clean compile_commands

all: dev

dev: MODE=dev
dev: $(TARGET) compile_commands

release: MODE=release
release: $(TARGET) compile_commands

# Build binary
$(TARGET): $(OBJ_FILES)
	@mkdir -p $(dir $(BUILD_DIR)/$@)
	@echo "🔨 Linking $(BUILD_DIR)/$@ for $(OS)/$(ARCH) ($(MODE))"
	@$(CC) $(CFLAGS) $(OBJ_FILES) -o $(BUILD_DIR)/$@ $(LDFLAGS)

# Compile objects
$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	@echo "📝 Compiling $< ($(OS)/$(ARCH))"
	@$(CC) $(CFLAGS) $(if $(TRIPLE),-target $(TRIPLE)) -c $< -o $@

# Compile commands
.compile_hash:
	@echo "" > .compile_hash

compile_commands:
	@mkdir -p $(BUILD_DIR)
	@CURRENT_HASH=$(SRC_HASH) ; \
	if [ ! -f .compile_hash ] || [ "$$CURRENT_HASH" != "$$(cat .compile_hash)" ]; then \
		echo "🧠 Source structure changed. Regenerating compile_commands.json..."; \
		bear --output compile_commands.json -- make -B MODE=$(MODE) OS=$(OS) ARCH=$(ARCH) FLAGS="$(FLAGS)" >/dev/null; \
		echo "$$CURRENT_HASH" > .compile_hash; \
	else \
		echo "✅ Source structure unchanged. compile_commands.json is up to date."; \
	fi

# Clean
clean:
	rm -rf $(BUILD_DIR) compile_commands.json .compile_hash
	@echo "🧹 Cleaned build files."
