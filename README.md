# TCP/IP for Windows 3.1

A free, open source `WINSOCK.DLL` for 16-bit Windows 3.1, with an installer
and a network monitor. By WaldoJim42. **Built with Claude.**

**This is an early beta.** So far it has only been run in an emulator (86Box,
as a 286 and as a Pentium 75, with an NE2000 network card), not on real
hardware.

## What it does

- All of the Winsock 1.1 functions, TCP and UDP, up to 16 sockets
- DHCP, or addresses you type in
- Finds your packet driver by itself
- A network monitor that shows your address and transfer speeds, with a
  settings window
- About 1,000 KB/s on a Pentium and 170 KB/s on a 286, over emulated 10 Mbit
  Ethernet

The TCP/IP core is [lwIP](https://savannah.nongnu.org/projects/lwip/).

## What you need

- A 286 or better
- Windows 3.1, in Standard or 386 Enhanced mode
- A network card, and a DOS packet driver for it
- `WINPKT.COM`, loaded after the packet driver

The packet driver and `WINPKT` are not included.

Web browsers tend to need more than the network does: Netscape 3 wants a 486,
and Internet Explorer 3 a 386.

## Installing

Download the floppy image from the
[Releases](../../releases) page, write it to a disk (or mount it in your
emulator), and follow `README.TXT` on it. In short:

1. In `AUTOEXEC.BAT`, load your packet driver and then `WINPKT`. For an NE2000
   card, with your card's IRQ and I/O address:

       C:\NET\NE2000.COM 0x60 10 0x300
       C:\NET\WINPKT.COM 0x60

2. In Windows, run `A:\SETUP.EXE`, then restart Windows.

## What has been tried

On a 286, the test programs on the floppy work. Browsers, on a Pentium:

| Program | Result |
|---|---|
| Netscape Navigator 3.04 | Works |
| Netscape Communicator 4.03 | Works |
| Internet Explorer 3 | Works |
| Internet Explorer 5 | Connects, but freezes while drawing large pages, and downloads have failed. An earlier copy also failed downloads with Trumpet Winsock. |

## Limitations

- Ethernet only: no dial-up (SLIP or PPP)
- No out-of-band data
- UDP datagrams larger than 1472 bytes cannot be sent
- Only one address-to-name lookup at a time

## Reporting a problem

Add these two lines to `WINSOCK.INI` in your Windows `SYSTEM` folder, restart
Windows, make the problem happen, then exit Windows:

    [Debug]
    Log=yes

Attach `WINSOCK.LOG`, from the same folder, to your report, and say what
network card and program you were using.

## Building

You need [Open Watcom v2](https://github.com/open-watcom/open-watcom-v2) and
[NASM](https://www.nasm.us/).

    WATCOM=/path/to/openwatcom src/build_winsock.sh build

That builds for the 286 and up. Add `386` to the end for a build that uses 386
instructions.

The script was written on an Apple Silicon Mac. On other systems, change
`armo64` in it to the Open Watcom binaries folder for yours.

## License

The code written for this project is under the [BSD Zero Clause License](LICENSE):
do what you like with it. lwIP and the Open Watcom runtime library keep their
own licenses; see [LICENSE.TXT](LICENSE.TXT).
