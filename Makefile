# PrismNet - build with bebbo amiga-gcc under WSL:
#   wsl -e bash -lc 'cd /mnt/c/projects/PrismNet && PATH=/opt/amiga/bin:$PATH make'
# Targets: all (default), clean.  DEBUG=1 enables lwIP debug output.

CC      = m68k-amigaos-gcc
AR      = m68k-amigaos-ar

CPU    ?= -m68000
# The core (lwIP + port + core/) is built for speed, everything else for size.
COREOPT ?= -O2 -DPN_CORE
CFLAGS  = $(CPU) -Os -noixemul -fomit-frame-pointer -Wall -Wno-pointer-sign \
          -Iport/include -Ilwip/src/include
LDFLAGS = $(CPU) -noixemul
ifeq ($(DEBUG),1)
CFLAGS += -DPRISMNET_DEBUG
OBJ     = build/objdebug
OUT     = out/debug
endif
ifeq ($(PROFILE),1)
CFLAGS += -DPN_PROFILE
OBJ     = build/objprof
OUT     = out/prof
endif

OBJ    ?= build/obj
OUT    ?= out

LWIP_SRC = $(wildcard lwip/src/core/*.c) $(wildcard lwip/src/core/ipv4/*.c) \
           $(wildcard lwip/src/core/ipv6/*.c) \
           lwip/src/netif/ethernet.c \
           lwip/src/apps/sntp/sntp.c \
           $(wildcard lwip/src/apps/mdns/*.c)
PORT_SRC = port/pnsys.c port/sanaif.c port/serslip.c port/pnclient.c port/pnmem.c port/netbiosns.c port/chksum.S

LWIP_OBJ = $(patsubst lwip/src/%.c,$(OBJ)/lwip/%.o,$(LWIP_SRC))
# libnix's 64 KB stdio buffers stop programs starting on small machines
STDIO_OBJ = $(OBJ)/port/pnstdio.o
PORT_OBJ = $(patsubst port/%.S,$(OBJ)/port/%.o,$(patsubst port/%.c,$(OBJ)/port/%.o,$(PORT_SRC)))

CORE_SRC = core/core.c core/csock.c core/resolv.c core/config.c core/netstats.c
CORE_OBJ = $(patsubst core/%.c,$(OBJ)/core/%.o,$(CORE_SRC))

all: nettools servers nfs smb update printer $(OUT)/PrismNet $(OUT)/bsdsocket.library $(OUT)/usergroup.library $(OUT)/PrismMon $(OUT)/PrismNetPrefs $(OUT)/bsdtest $(OUT)/bsdstress $(OUT)/ugtest $(OUT)/ugdump $(OUT)/rsquery $(OUT)/rscfg $(OUT)/iftest $(OUT)/pnpreload $(OUT)/pntest $(OUT)/carddiag $(OUT)/S2Devs

# The update check (C:PrismNetUpdate): the shared update tool, 68020+ like
# AmiSSL itself. Needs the AmiSSL SDK (https://github.com/jens-maus/amissl,
# Apache 2.0) in AMISSL_INC; without it the tool is skipped with a note.
AMISSL_INC ?= $(HOME)/amissl-sdk/include
UPD_SRC = tools/update/update.c tools/update/upd_prismnet.c tools/update/upd_cfg.h
update:
	@if [ -d "$(AMISSL_INC)" ]; then $(MAKE) --no-print-directory $(OUT)/PrismNetUpdate; 	 else echo "note: no AmiSSL SDK in $(AMISSL_INC), PrismNetUpdate not built"; fi
$(OUT)/PrismNetUpdate: $(UPD_SRC)
	@mkdir -p $(OUT)
	$(CC) -m68020 -O2 -noixemul -Wall -Wno-pointer-sign -fomit-frame-pointer -I"$(AMISSL_INC)" -s -o $@ tools/update/update.c tools/update/upd_prismnet.c

# The network printer port (printer/): prismprint.device for printer.device
# (OS 3.2: Prefs/Printer names it), the same device as parallel.device for
# OS 3.1 (out/netpar/), and the PrismPrint settings/test tool.
PP_DEV = printer/start.S printer/prismprint.c lib/support.S
printer: $(OUT)/prismprint.device $(OUT)/netpar/parallel.device $(OUT)/PrismPrint
$(OUT)/prismprint.device: $(PP_DEV)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -ffreestanding -fno-builtin -nostartfiles -nostdlib -s -o $@ $(PP_DEV)
$(OUT)/netpar/parallel.device: $(PP_DEV)
	@mkdir -p $(OUT)/netpar
	$(CC) $(CFLAGS) -DPP_PARALLEL -ffreestanding -fno-builtin -nostartfiles -nostdlib -s -o $@ $(PP_DEV)
$(OUT)/PrismPrint: printer/prismprint_cli.c $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $^
# Printer port test helpers (not packaged): prtopen opens printer.device (or
# a port device) and writes a line; pptrace prints the trace a PP_DEBUG
# device keeps after its base (out/diag/prismprint.device, .../parallel.device).
printer-test: $(OUT)/diag/prtopen $(OUT)/diag/pptrace $(OUT)/diag/prismprint.device $(OUT)/diag/netpar/parallel.device
$(OUT)/diag/prtopen: printer/prtopen.c
	@mkdir -p $(OUT)/diag
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $<
$(OUT)/diag/pptrace: printer/pptrace.c
	@mkdir -p $(OUT)/diag
	$(CC) $(CFLAGS) $(LDFLAGS) -Wno-format -s -o $@ $<
$(OUT)/diag/prismprint.device: $(PP_DEV)
	@mkdir -p $(OUT)/diag
	$(CC) $(CFLAGS) -DPP_DEBUG -ffreestanding -fno-builtin -nostartfiles -nostdlib -s -o $@ $(PP_DEV)
$(OUT)/diag/netpar/parallel.device: $(PP_DEV)
	@mkdir -p $(OUT)/diag/netpar
	$(CC) $(CFLAGS) -DPP_DEBUG -DPP_PARALLEL -ffreestanding -fno-builtin -nostartfiles -nostdlib -s -o $@ $(PP_DEV)
$(OBJ)/liblwip.a: $(LWIP_OBJ)
	$(AR) rcs $@ $^

$(OBJ)/lwip/%.o: lwip/src/%.c port/include/lwipopts.h port/include/arch/cc.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(COREOPT) -c -o $@ $<

$(OBJ)/port/%.o: port/%.c port/include/lwipopts.h $(wildcard port/include/prismnet/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(COREOPT) -c -o $@ $<

$(OBJ)/port/%.o: port/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c -o $@ $<

$(OBJ)/core/%.o: core/%.c core/core.h core/config.h port/include/lwipopts.h $(wildcard port/include/prismnet/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(COREOPT) -c -o $@ $<

$(OBJ)/tools/%.o: tools/%.c port/include/lwipopts.h $(wildcard port/include/prismnet/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# Network filesystems (docs/NFSCLIENT.md, docs/SMBCLIENT.md): a shared DOS
# handler core in tools/netfs plus one protocol backend per handler.
# prismnfs-handler = core + NFS backend. A DOS handler has no startup code:
# nfs_start.o must come first; libnix is linked only for its pure helpers.
NETFS_CFLAGS = $(CFLAGS) -Itools/netfs -Itools/nfs
NETFS_H = $(wildcard tools/netfs/*.h) $(wildcard tools/nfs/*.h)
NFS_OBJ = $(OBJ)/tools/nfs/nfs_start.o $(OBJ)/tools/netfs/core.o \
          $(OBJ)/tools/netfs/names.o $(OBJ)/tools/netfs/net_amiga.o $(OBJ)/tools/netfs/nbname.o \
          $(OBJ)/tools/nfs/backend.o $(OBJ)/tools/nfs/nfs3.o \
          $(OBJ)/tools/nfs/rpc.o $(OBJ)/tools/nfs/xdr.o
$(OBJ)/tools/netfs/%.o: tools/netfs/%.c $(NETFS_H)
	@mkdir -p $(dir $@)
	$(CC) $(NETFS_CFLAGS) -c -o $@ $<
$(OBJ)/tools/nfs/%.o: tools/nfs/%.c $(NETFS_H)
	@mkdir -p $(dir $@)
	$(CC) $(NETFS_CFLAGS) -c -o $@ $<
$(OBJ)/tools/nfs/%.o: tools/nfs/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c -o $@ $<
$(OUT)/prismnfs-handler: $(NFS_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -nostartfiles -s -o $@ $^
$(OUT)/ShareUnmount: tools/netfs/shareunmount.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $<
$(OUT)/nfstest: tools/netfs/nfstest.c tools/smb/crypto.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Itools/netfs -Itools/smb $(LDFLAGS) -s -o $@ $^
$(OUT)/hog: tools/hog.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $<
$(OUT)/walk: tools/netfs/walk.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $<
$(OUT)/parenttest: tools/netfs/parenttest.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $<
nfs: $(OUT)/prismnfs-handler $(OUT)/ShareUnmount $(OUT)/nfstest $(OUT)/parenttest $(OUT)/hog $(OUT)/walk

# prismsmb-handler = the same core (built again: handles hold a share path,
# FS_FHSIZE=260) + the SMB2 backend (docs/SMBCLIENT.md)
SMB_CFLAGS = $(CFLAGS) -Itools/netfs -Itools/smb -DFS_FHSIZE=260
SMB_H = $(wildcard tools/netfs/*.h) $(wildcard tools/smb/*.h)
SMB_OBJ = $(OBJ)/tools/smb/smb_start.o $(OBJ)/tools/smb/core.o \
          $(OBJ)/tools/netfs/names.o $(OBJ)/tools/netfs/net_amiga.o $(OBJ)/tools/netfs/nbname.o \
          $(OBJ)/tools/smb/backend.o $(OBJ)/tools/smb/smb2.o $(OBJ)/tools/smb/crypto.o           $(OBJ)/tools/smb/passreq.o
$(OBJ)/tools/smb/core.o: tools/netfs/core.c $(SMB_H)
	@mkdir -p $(dir $@)
	$(CC) $(SMB_CFLAGS) -c -o $@ $<
$(OBJ)/tools/smb/%.o: tools/smb/%.c $(SMB_H)
	@mkdir -p $(dir $@)
	$(CC) $(SMB_CFLAGS) -c -o $@ $<
$(OBJ)/tools/smb/%.o: tools/smb/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c -o $@ $<
$(OUT)/prismsmb-handler: $(SMB_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -nostartfiles -s -o $@ $^
$(OUT)/hashbench: tools/smb/hashbench.c tools/smb/crypto.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Itools/netfs -Itools/smb $(LDFLAGS) -s -o $@ $^    # the handler's flags
$(OUT)/SMBShares: tools/smb/smbshares.c tools/smb/smb2.c tools/smb/crypto.c tools/netfs/net_amiga.c tools/netfs/nbname.c $(SMB_H)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Itools/netfs -Itools/smb $(LDFLAGS) -s -o $@ tools/smb/smbshares.c tools/smb/smb2.c tools/smb/crypto.c tools/netfs/net_amiga.c tools/netfs/nbname.c
smb: $(OUT)/prismsmb-handler $(OUT)/hashbench $(OUT)/SMBShares $(OUT)/dirbench
$(OUT)/dirbench: tools/netfs/dirbench.c
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) -s -o $@ $<

# Host tests of the SMB layer (native gcc, WSL): crypto vectors, smbtool
SMB_HOST = -O1 -Wall -Itools/netfs -Itools/smb
# Parser checks with crafted replies, under AddressSanitizer (no network)
smbunit: build/smbunit
build/smbunit: tools/smb/smbunit.c tools/smb/smb2.c tools/smb/crypto.c $(SMB_H)
	@mkdir -p build
	gcc -O1 -g -fsanitize=address -Wall -Wno-unused-function -Itools/netfs -Itools/smb -o $@ tools/smb/smbunit.c tools/smb/crypto.c tools/netfs/net_posix.c tools/netfs/nbname.c
# the DHCP retry and lease timing of lwipopts.h (tools/gate.py runs it)
dhcptest: build/dhcptest
build/dhcptest: test/host/dhcptest.c port/include/lwipopts.h
	@mkdir -p build
	gcc -O2 -Wall -Iport/include -o $@ $<

xdrtest: build/xdrtest
build/xdrtest: tools/nfs/xdrtest.c tools/nfs/xdr.c tools/nfs/xdr.h
	@mkdir -p build
	gcc -O1 -g -fsanitize=address -Wall -Itools/netfs -Itools/nfs -o $@ tools/nfs/xdrtest.c tools/nfs/xdr.c
cryptotest: build/cryptotest
build/cryptotest: tools/smb/crypto.c tools/smb/cryptotest.c $(SMB_H)
	@mkdir -p build
	gcc $(SMB_HOST) -o $@ tools/smb/crypto.c tools/smb/cryptotest.c
smbtool: build/smbtool
build/smbtool: tools/smb/smb2.c tools/smb/crypto.c tools/smb/smbtool.c tools/netfs/net_posix.c tools/netfs/nbname.c $(SMB_H)
	@mkdir -p build
	gcc $(SMB_HOST) -DSMB_SIGNLOG -o $@ tools/smb/smb2.c tools/smb/crypto.c tools/smb/smbtool.c tools/netfs/net_posix.c tools/netfs/nbname.c

# Host test of the NFS protocol layer (native gcc, run in WSL):
#   make nfstool && build/nfstool 192.168.1.10:/volume1/amigatest ls
NFS_HOST_SRC = tools/nfs/xdr.c tools/nfs/rpc.c tools/nfs/nfs3.c tools/netfs/names.c \
               tools/netfs/net_posix.c tools/netfs/nbname.c tools/nfs/nfstool.c
nfstool: build/nfstool
build/nfstool: $(NFS_HOST_SRC) $(NETFS_H)
	@mkdir -p build
	gcc -O1 -Wall -Itools/netfs -Itools/nfs -o $@ $(NFS_HOST_SRC)

# Strip at link time (-s): m68k-amigaos-strip corrupts this binary's relocs.
$(OUT)/pntest: $(OBJ)/tools/pntest.o $(PORT_OBJ) $(OBJ)/liblwip.a $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

# -u ___stkinit links libnix's swapstack.o, which gives the core the stack
# __stack asks for. Without it __stack is silently ignored and the core runs
# on the 4 KB a new process gets: deep enough paths (ping's ICMP) overran it
# and corrupted the memory below, found at exit as guru 8100 0005.
$(OUT)/PrismNet: $(CORE_OBJ) $(PORT_OBJ) $(OBJ)/liblwip.a $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -Wl,-u,___stkinit -s -o $@ $^

# developer tools: pcsample (sampling profiler, see docs/PERFORMANCE.md) and an
# unstripped core with the same code as out/PrismNet, for tools/pcsample.py
prof-tools: $(OUT)/pcsample $(OUT)/PrismNet.sym
$(OUT)/pcsample: tools/pcsample.c
	@mkdir -p $(OUT)
	$(CC) $(CPU) -O2 -noixemul -Wall -Wno-pointer-sign -fomit-frame-pointer -s -o $@ $<
$(OUT)/PrismNet.sym: $(CORE_OBJ) $(PORT_OBJ) $(OBJ)/liblwip.a $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -Wl,-u,___stkinit -o $@ $^

# S2Devs: the installer's list and probe of loaded SANA-II drivers
# (docs/manual/08-tools.md)
$(OUT)/S2Devs: $(OBJ)/tools/s2devs.o $(OBJ)/tools/s2scan.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/carddiag: $(OBJ)/tools/carddiag.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

# bsdsocket.library: no startup code (lib_start.o must come first); libnix is
# linked only for its pure helpers (memcpy, strlen, ...).
$(OBJ)/lib/%.o: lib/%.c port/include/prismnet/pnmsg.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OBJ)/lib/%.o: lib/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c -o $@ $<

$(OUT)/bsdsocket.library: $(OBJ)/lib/lib_start.o $(OBJ)/lib/bsdsocket.o $(OBJ)/lib/support.o
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -nostartfiles -s -o $@ $^

# bsdtest is an ordinary bsdsocket client built against the NDK headers only.
$(OBJ)/test/%.o: tools/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -c -o $@ $<

$(OUT)/bsdtest: $(OBJ)/test/bsdtest.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/bsdstress: $(OBJ)/test/bsdstress.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/ugtest: $(OBJ)/test/ugtest.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/ugdump: $(OBJ)/test/ugdump.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/rsquery: $(OBJ)/test/rsquery.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/rscfg: $(OBJ)/test/rscfg.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/iftest: $(OBJ)/test/iftest.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/pnpreload: $(OBJ)/test/pnpreload.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/usergroup.library: $(OBJ)/lib/ug_start.o $(OBJ)/lib/usergroup.o $(OBJ)/lib/support.o
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -nostartfiles -s -o $@ $^

# Small-memory core for 68000 machines with about 1 MB: out/small/PrismNet
# (PN_SMALL in lwipopts.h: smaller window, buffers, heap, tables and stack).
small:
	$(MAKE) OBJ=build/objsmall OUT=out/small CFLAGS="$(CFLAGS) -DPN_SMALL" 		COREOPT="$(SMALLOPT) -DPN_CORE" out/small/PrismNet
SMALLOPT ?= -Os

# IPv6 core: out/ipv6/PrismNet (PN_IPV6 in lwipopts.h). The standard and small
# cores stay IPv4; the installer offers this one instead of the standard core.
ipv6:
	$(MAKE) OBJ=build/objv6 OUT=out/ipv6 CFLAGS="$(CFLAGS) -DPN_IPV6" out/ipv6/PrismNet

# 68020+ build of the core: out/020/PrismNet. Not shipped: on the emulated
# 68030 it measured no faster than the 68000 build (the core is no longer the
# bottleneck), see docs/PERFORMANCE.md.
core020:
	$(MAKE) CPU=-m68020 OBJ=build/obj020 OUT=out/020 out/020/PrismNet

# Test build with the passive loop probe: out/diag/PrismNet + out/diag/pndiag.
diag:
	$(MAKE) OBJ=build/objdiag OUT=out/diag CFLAGS="$(CFLAGS) -DPN_DIAGPORT" out/diag/PrismNet
	$(CC) $(CPU) -Os -noixemul -Wall -s -o out/diag/pndiag tools/pndiag.c
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -Iport/include -s -o out/diag/s2stat tools/s2stat.c
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -Iport/include -s -o out/diag/s2mcast tools/s2mcast.c

clean:
	rm -rf build $(OUT)

.PHONY: update small ipv6 servers all clean core020 diag nettools pktlog rxsumtest nfs nfstool smb cryptotest smbtool

# Test core for the receive sum (docs/PERFORMANCE.md): out/rxt/PrismNet compares
# every sum a driver or the copy hook hands in with its own pass and lets lwIP
# check every segment as well; PrismNet LOG shows the counts.
rxsumtest:
	$(MAKE) OBJ=build/objrxt OUT=out/rxt CFLAGS="$(CFLAGS) -DPN_RXSUM_TEST" out/rxt/PrismNet

# Diagnostic core that logs every frame (PrismNet LOG shows them).
pktlog:
	$(MAKE) OBJ=build/objpkt OUT=out/pkt CFLAGS="$(CFLAGS) -DPN_PKTLOG" out/pkt/PrismNet

# GUIs (GadTools; talk to the core directly through port/pnclient.c)
# their tab row is a submodule, shared with other programs
TABS = tools/GadToolsTabs/src
$(TABS)/tabs.c $(TABS)/tabs.h:
	@echo "$@ is missing. Run: git submodule update --init" >&2; exit 1
$(OBJ)/gui/%.o: tools/%.c $(TABS)/tabs.h $(wildcard port/include/prismnet/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -Iport/include -I$(TABS) -c -o $@ $<
$(OBJ)/gui/tabs.o: $(TABS)/tabs.c $(TABS)/tabs.h
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -c -o $@ $<

$(OBJ)/gui/prismprefs.o: tools/prefsshares_io.c tools/prefsshares_gui.c tools/prefsservices_io.c tools/prefsservices_gui.c
$(OUT)/PrismMon: $(OBJ)/gui/prismmon.o $(OBJ)/gui/tabs.o $(OBJ)/port/pnclient.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

$(OUT)/PrismNetPrefs: $(OBJ)/gui/prismprefs.o $(OBJ)/gui/tabs.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

# Servers: inetd and the services it starts (plain bsdsocket programs, any stack)
SERVERS = $(OUT)/inetd $(OUT)/ftpd $(OUT)/telnetd $(OUT)/httpd
servers: $(SERVERS)
$(OBJ)/srv/%.o: tools/srv/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -c -o $@ $<
$(OUT)/inetd: $(OBJ)/srv/inetd.o $(STDIO_OBJ)
$(OUT)/ftpd: $(OBJ)/srv/ftpd.o $(STDIO_OBJ)
$(OUT)/telnetd: $(OBJ)/srv/telnetd.o $(STDIO_OBJ)
$(OUT)/httpd: $(OBJ)/srv/httpd.o $(STDIO_OBJ)
$(SERVERS):
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^

# Network tools (plain bsdsocket clients, any stack)
NETTOOLS = $(OUT)/ping $(OUT)/traceroute $(OUT)/nslookup $(OUT)/httpbench $(OUT)/NetCtl $(OUT)/ftp $(OUT)/rsh $(OUT)/Online $(OUT)/Offline
nettools: $(NETTOOLS) $(OUT)/wget
$(OBJ)/net/%.o: tools/net/%.c tools/net/nettools.h tools/net/netclient.h $(wildcard port/include/prismnet/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -Iport/include -c -o $@ $<
$(OUT)/ping: $(OBJ)/net/ping.o $(STDIO_OBJ)
$(OUT)/traceroute: $(OBJ)/net/traceroute.o $(STDIO_OBJ)
$(OUT)/httpbench: $(OBJ)/net/httpbench.o $(STDIO_OBJ)
$(OUT)/NetCtl: $(OBJ)/net/netctl.o $(STDIO_OBJ)
$(OUT)/ftp: $(OBJ)/net/ftp.o $(STDIO_OBJ)
$(OUT)/rsh: $(OBJ)/net/rsh.o $(STDIO_OBJ)
$(OUT)/Online: $(OBJ)/net/online.o $(STDIO_OBJ)
$(OUT)/Offline: $(OBJ)/net/offline.o $(STDIO_OBJ)
$(OBJ)/net/offline.o: tools/net/online.c
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -Wall -Wno-pointer-sign -Iport/include -DOFFLINE -c -o $@ $<
# wget: https through AmiSSL when its SDK is there (see update:), else http only
WGET_SSL = $(if $(wildcard $(AMISSL_INC)),-DWGET_SSL -I"$(AMISSL_INC)")
$(OBJ)/net/wget.o: tools/net/wget.c tools/net/netclient.h
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -Os -noixemul -fomit-frame-pointer -Wall -Wno-pointer-sign $(WGET_SSL) -c -o $@ $<
$(OUT)/wget: $(OBJ)/net/wget.o $(STDIO_OBJ)
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^
$(OUT)/nslookup: $(OBJ)/net/nslookup.o $(OBJ)/port/pnclient.o $(STDIO_OBJ)
$(NETTOOLS):
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) -s -o $@ $^
