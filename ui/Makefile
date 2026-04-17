# Include paths use repo-root prefixes (ui/..., solver/..., etc.)
#
# From this directory:  make backend     → uses -I.. (parent = repo root)
# From repo root:       make -f ui/Makefile poker-ui-backend   → uses -I.

CXX = g++
CXXFLAGS = -std=c++17 -O2 -Wall

# Build while cwd is ui/ (typical: cd ui && make backend)
backend: backend.cpp
	$(CXX) $(CXXFLAGS) -I.. -o $@ $<

# Build while cwd is repo root
poker-ui-backend: ui/backend.cpp
	$(CXX) $(CXXFLAGS) -I. -o $@ $<

all: poker-ui-backend

clean:
	rm -f backend poker-ui-backend

.PHONY: all clean backend
