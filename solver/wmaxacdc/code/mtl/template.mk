##
##  Template makefile for Standard, Profile, Debug, Release, and Release-static versions
##
##    eg: "make rs" for a statically linked release version.
##        "make d"  for a debug version (no optimizations).
##        "make"    for the standard version (optimized, but with debug information and assertions active)

## Cplex library location (configure these variables)
LINUX_CPLEXLIBDIR   ?= /scratch/maxsat/extsolvers/cplex/cplex/lib/x86-64_linux/static_pic
LINUX_CPLEXINCDIR   ?= /scratch/maxsat/extsolvers/cplex/cplex/include

#
##If you want to build on macos
DARWIN_CPLEXLIBDIR   ?= /Applications/CPLEX_Studio221/cplex/lib/x86-64_osx/static_pic/
DARWIN_CPLEXINCDIR   ?= /Applications/CPLEX_Studio221/cplex/include

ifeq "$(shell uname)" "Linux"
CPLEXLIBDIR   =$(LINUX_CPLEXLIBDIR)
CPLEXINCDIR   =$(LINUX_CPLEXINCDIR)
endif
ifeq "$(shell uname)" "Darwin"
CPLEXLIBDIR   =$(DARWIN_CPLEXLIBDIR)
CPLEXINCDIR   =$(DARWIN_CPLEXINCDIR)
endif

PWD        = $(shell pwd)
EXEC      ?= $(notdir $(PWD))

CSRCS      = $(wildcard $(PWD)/*.cc)
DSRCS      = $(foreach dir, $(DEPDIR), $(filter-out $(MROOT)/$(dir)/Main.cc, $(wildcard $(MROOT)/$(dir)/*.cc)))
CHDRS      = $(wildcard $(PWD)/*.h)
COBJS      = $(CSRCS:.cc=.o) $(DSRCS:.cc=.o)

ALLDEPDIR  = $(DEPDIR) satlike3.0 mhsiface scipmaxsat
ALLDSRCS   = $(foreach dir, $(ALLDEPDIR), $(filter-out $(MROOT)/$(dir)/Main.cc, $(wildcard $(MROOT)/$(dir)/*.cc)))
ALLCOBJS   = $(CSRCS:.cc=.o) $(ALLDSRCS:.cc=.o)

ALLPCOBJS  = $(addsuffix p,  $(ALLCOBJS))
ALLDCOBJS  = $(addsuffix d,  $(ALLCOBJS))
ALLRCOBJS  = $(addsuffix r,  $(ALLCOBJS))

PCOBJS     = $(addsuffix p,  $(COBJS))
DCOBJS     = $(addsuffix d,  $(COBJS))
RCOBJS     = $(addsuffix r,  $(COBJS))


#Custom WMaxCDCLflags to enable or disable functionalities
#All stated negative so that by default no extra flag means default solver

CXX       ?= g++
CFLAGS    ?= -Wall -Wno-parentheses -std=c++14
LFLAGS    ?= -Wall

COPTIMIZE ?= -O3

CFLAGS    += -I$(MROOT)
LFLAGS    += -lz

ifeq ($(MAXHS),1)
	CFLAGS += -D FLAG_MAXHS -I$(MROOT)/mhs
	LFLAGS += -L$(MROOT)/mhs/build/release/lib -lmaxhs  -L$(CPLEXLIBDIR)  -lcplex -lpthread -ldl
endif

ifeq ($(USE_SCIP),1)
  SCIP_LIB_DIR = $(MROOT)/deps/scipoptsuite/build/lib
  # Check if the library directory exists
  ifeq ($(wildcard $(SCIP_LIB_DIR)),)
    $(error SCIP library directory not found: $(SCIP_LIB_DIR))
  endif
  CFLAGS += -D FLAG_USE_SCIP -I$(MROOT)/deps/scipoptsuite/build/scip -I$(MROOT)/deps/scipoptsuite/scip/src
  LFLAGS += -L$(SCIP_LIB_DIR) -lscip -lsoplex
endif

ifeq ($(LS),1)
	CFLAGS+= -D FLAG_LS
endif

# Add git commit info to the executable
IS_GIT := $(shell git rev-parse --is-inside-work-tree 2>/dev/null)
ifeq ($(IS_GIT),true)
	GIT_COMMIT_HASH := $(shell git rev-parse --short HEAD)
	GIT_BRANCH := $(shell git rev-parse --abbrev-ref HEAD)
	BUILD_DATE := $(shell date +%Y-%m-%d-%H:%M:%S)

	CFLAGS += -DGIT_COMMIT_HASH=\"$(GIT_COMMIT_HASH)\"
	CFLAGS += -DGIT_BRANCH=\"$(GIT_BRANCH)\"
	CFLAGS += -DBUILD_DATE=\"$(BUILD_DATE)\"
endif

.PHONY : s p d r rs clean 

s:	$(EXEC)
p:	$(EXEC)_profile
d:	$(EXEC)_debug
r:	$(EXEC)_release
rs:	$(EXEC)_static

libs:	lib$(LIB)_standard.a
libp:	lib$(LIB)_profile.a
libd:	lib$(LIB)_debug.a
libr:	lib$(LIB)_release.a

## Compile options
%.o:			CFLAGS +=$(COPTIMIZE) -g -D DEBUG
%.op:			CFLAGS +=$(COPTIMIZE) -pg -g -D NDEBUG
%.od:			CFLAGS +=-O0 -g -D DEBUG
%.or:			CFLAGS +=$(COPTIMIZE) -g -D NDEBUG

## Link options
$(EXEC):		LFLAGS += -g
$(EXEC)_profile:	LFLAGS += -g -pg
$(EXEC)_debug:		LFLAGS += -g
#$(EXEC)_release:	LFLAGS += ...
$(EXEC)_static:		LFLAGS += --static

## Dependencies
$(EXEC):		$(COBJS)
$(EXEC)_profile:	$(PCOBJS)
$(EXEC)_debug:		$(DCOBJS)
$(EXEC)_release:	$(RCOBJS)
$(EXEC)_static:		$(RCOBJS)

lib$(LIB)_standard.a:	$(filter-out */Main.o,  $(COBJS))
lib$(LIB)_profile.a:	$(filter-out */Main.op, $(PCOBJS))
lib$(LIB)_debug.a:	$(filter-out */Main.od, $(DCOBJS))
lib$(LIB)_release.a:	$(filter-out */Main.or, $(RCOBJS))


## Build rule
## WMaxACDC (as MaxACDC, C21): every object writes its own dependency file (<object>.d) while it compiles, so a
## change to any header it includes, in any directory, rebuilds it. The former depend.mk covered the objects of
## this directory only, so a change to core/Solver.h left the core objects stale.
%.o %.op %.od %.or:	%.cc
	@echo Compiling: $(subst $(MROOT)/,,$@)
	@$(CXX) $(CFLAGS) -MMD -MP -MF $@.d -MT $@ -c -o $@ $<

## Linking rules (standard/profile/debug/release)
$(EXEC) $(EXEC)_profile $(EXEC)_debug $(EXEC)_release $(EXEC)_static:
	@echo Linking: "$@ ( $(foreach f,$^,$(subst $(MROOT)/,,$f)) )"
	@$(CXX) $^ $(LFLAGS) -o $@

## Library rules (standard/profile/debug/release)
lib$(LIB)_standard.a lib$(LIB)_profile.a lib$(LIB)_release.a lib$(LIB)_debug.a:
	@echo Making library: "$@ ( $(foreach f,$^,$(subst $(MROOT)/,,$f)) )"
	@$(AR) -rcsv $@ $^

## Library Soft Link rule:
libs libp libd libr:
	@echo "Making Soft Link: $^ -> lib$(LIB).a"
	@ln -sf $^ lib$(LIB).a

## Clean rule
clean:
	@rm -f $(EXEC) $(EXEC)_profile $(EXEC)_debug $(EXEC)_release $(EXEC)_static \
	  $(COBJS) $(PCOBJS) $(DCOBJS) $(RCOBJS) \
	  $(ALLCOBJS) $(ALLPCOBJS) $(ALLDCOBJS) $(ALLRCOBJS) \
	  $(addsuffix .d,$(ALLCOBJS) $(ALLPCOBJS) $(ALLDCOBJS) $(ALLRCOBJS)) \
	  *.core depend.mk

## Dependencies on headers (WMaxACDC, as MaxACDC, C21): the files the build rule writes, in place of depend.mk

-include $(MROOT)/mtl/config.mk
-include $(wildcard $(addsuffix .d,$(ALLCOBJS) $(ALLPCOBJS) $(ALLDCOBJS) $(ALLRCOBJS)))
