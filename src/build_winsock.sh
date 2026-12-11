#!/bin/sh
# Build WINSOCK.DLL, the network monitor, SETUP and the test programs.
# Usage: src/build_winsock.sh <output directory> [286|386]
# The 286 build (the default) runs on a 286 or better. The 386 build needs a
# 386 or better.
set -e

if [ -z "$1" ]; then
    echo "usage: $0 <output directory> [286|386]" >&2
    exit 1
fi
Output_Dir="$1"
case "${2:-286}" in
    286) Cpu_Option="-2"; Assembler_Option="" ;;
    386) Cpu_Option="-3"; Assembler_Option="-DBUILD_386" ;;
    *)   echo "unknown processor '$2': use 286 or 386" >&2; exit 1 ;;
esac

export WATCOM="${WATCOM:-$HOME/claude/tools/openwatcom}"
export PATH="$WATCOM/armo64:$PATH"
export INCLUDE="$WATCOM/h:$WATCOM/h/win"

Source_Dir="$(cd "$(dirname "$0")" && pwd)"
Lwip_Dir="$Source_Dir/../third_party/lwip/src"
mkdir -p "$Output_Dir"
cd "$Output_Dir"

# Large memory model, C99. -bd builds for a DLL, and -zu tells the
# compiler the stack (the caller's) is not in the DLL's data segment. -s turns
# off stack checks, which assume a program's own stack and misfire in a DLL.
Dll_Options="-zq $Cpu_Option -ml -zu -bd -s -bt=windows -za99 -w3"

# A notice stored inside every file we build (at most 255 characters). The
# Open Watcom license asks for one wherever its runtime library is included.
Notice="By WaldoJim42, built with Claude. See LICENSE.TXT. Includes lwIP and \
the Open Watcom runtime, source at github.com/open-watcom/open-watcom-v2 \
(Sybase Open Watcom Public License)."
# The same as a file of linker instructions, for the programs built with wcl
echo "option description '$Notice'" > notice.lnk
Link_Notice='-"@notice.lnk"'

# Linker instructions. The numbers are the standard Winsock 1.1 ordinals,
# which programs use to find each function.
cat > winsock.lnk <<EOF
system windows dll initinstance memory
name winsock.dll
option modname=WINSOCK
option oneautodata
option heapsize=4k
option description '$Notice'
option map=winsock.map
libfile $WATCOM/lib286/win/libentry.obj
export WEP.500 RESIDENT
export WSASTARTUP.115
export WSACLEANUP.116
export __WSAFDISSET.151
export LWIPGETSTATISTICS.1000
export ACCEPT.1
export BIND.2
export CLOSESOCKET.3
export CONNECT.4
export GETPEERNAME.5
export GETSOCKNAME.6
export GETSOCKOPT.7
export HTONL.8
export HTONS.9
export INET_ADDR.10
export INET_NTOA.11
export IOCTLSOCKET.12
export LISTEN.13
export NTOHL.14
export NTOHS.15
export RECV.16
export RECVFROM.17
export SELECT.18
export SEND.19
export SENDTO.20
export SETSOCKOPT.21
export SHUTDOWN.22
export SOCKET.23
export GETHOSTBYADDR.51
export GETHOSTBYNAME.52
export GETPROTOBYNAME.53
export GETPROTOBYNUMBER.54
export GETSERVBYNAME.55
export GETSERVBYPORT.56
export GETHOSTNAME.57
export WSAASYNCSELECT.101
export WSAASYNCGETHOSTBYADDR.102
export WSAASYNCGETHOSTBYNAME.103
export WSAASYNCGETPROTOBYNUMBER.104
export WSAASYNCGETPROTOBYNAME.105
export WSAASYNCGETSERVBYPORT.106
export WSAASYNCGETSERVBYNAME.107
export WSACANCELASYNCREQUEST.108
export WSASETBLOCKINGHOOK.109
export WSAUNHOOKBLOCKINGHOOK.110
export WSAGETLASTERROR.111
export WSASETLASTERROR.112
export WSACANCELBLOCKINGCALL.113
export WSAISBLOCKING.114
EOF

for source_file in "$Lwip_Dir"/core/*.c "$Lwip_Dir"/core/ipv4/*.c \
                   "$Lwip_Dir"/netif/ethernet.c \
                   "$Source_Dir"/pktdrv.c "$Source_Dir"/netif_pktdrv.c \
                   "$Source_Dir"/settings.c "$Source_Dir"/lookup.c \
                   "$Source_Dir"/tcpconn.c "$Source_Dir"/reverse.c "$Source_Dir"/udpconn.c \
                   "$Source_Dir"/winsock_dll.c "$Source_Dir"/winsock_async.c \
                   "$Source_Dir"/winsock_control.c \
                   "$Source_Dir"/winsock_server.c \
                   "$Source_Dir"/winsock_datagram.c \
                   "$Source_Dir"/winsock_database.c \
                   "$Source_Dir"/winsock_tasks.c "$Source_Dir"/debuglog.c; do
    object_file="$(basename "$source_file" .c).obj"
    wcc $Dll_Options -i="$Source_Dir" -i="$Source_Dir/port" \
        -i="$Lwip_Dir/include" -i="$INCLUDE" -fo="$object_file" "$source_file"
    echo "file $object_file" >> winsock.lnk
done

nasm -f obj $Assembler_Option -o pktrecv.obj "$Source_Dir/pktrecv.asm"
echo "file pktrecv.obj" >> winsock.lnk

wlink option quiet @winsock.lnk

# The rest are ordinary Windows programs, linked to WINSOCK.DLL if they use it
for program in socktest fetchtest helptest asynctst servtest speedtst \
               moretest; do
    wcl -zq $Cpu_Option -ml -bt=windows -l=windows -k8192 -i="$Source_Dir" \
        "$Link_Notice" \
        -fe="$program.exe" "$Source_Dir/$program.c" winsock.lib
done

# SETUP and the network monitor show the license, which is built into them.
# A Windows edit box needs CR LF line endings and a zero byte at the end.
awk '{ printf "%s\r\n", $0 }' "$Source_Dir/../LICENSE.TXT" > license.bin
printf '\0' >> license.bin

# Compile a resource file and attach it to its program
add_resources() {
    wrc -q -bt=windows -i="$Source_Dir" -i="$WATCOM/h/win" -i="$WATCOM/h" \
        -i=. -r -fo="$1.res" "$Source_Dir/$1.rc"
    wrc -q -bt=windows "$1.res" "$1.exe"
}

# SETUP also needs ddeml.lib, to talk to Program Manager
wcl -zq $Cpu_Option -ml -bt=windows -l=windows -k8192 -i="$Source_Dir" -fe=setup.exe \
    "$Link_Notice" \
    "$Source_Dir/setup.c" "$Source_Dir/about.c" ddeml.lib
add_resources setup

wcl -zq $Cpu_Option -ml -bt=windows -l=windows -k8192 -i="$Source_Dir" -fe=netmon.exe \
    "$Link_Notice" \
    "$Source_Dir/netmon.c" "$Source_Dir/settingsdlg.c" "$Source_Dir/about.c" \
    winsock.lib
add_resources netmon
