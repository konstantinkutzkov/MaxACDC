EXEC      = wmaxacdc
DEPDIR    = mtl utils core

ifeq ($(LS),1)
	DEPDIR += satlike3.0
endif

ifeq ($(MAXHS),1)
	DEPDIR += mhsiface
endif

ifeq ($(USE_SCIP),1)
	DEPDIR += scipmaxsat
endif


MROOT = ../

include $(MROOT)/mtl/template.mk
