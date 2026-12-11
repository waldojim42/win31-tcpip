TCP/IP for Windows 3.1
by WaldoJim42 - Built with Claude
License: see LICENSE.TXT

NEEDS: a 386 or better, Windows 3.1 in 386 Enhanced mode, a network card,
and a DOS packet driver for that card.


1. LOAD THE PACKET DRIVER (in DOS, before Windows)

   This disk does not include a packet driver. Get the one for your network
   card, and WINPKT.COM, and put them in C:\NET. Then add two lines to
   C:\AUTOEXEC.BAT. For an NE2000 compatible card:

       C:\NET\NE2000.COM 0x60 10 0x300
       C:\NET\WINPKT.COM 0x60

   Replace 10 with your card's IRQ and 0x300 with its I/O address.
   For any other card, use that card's own packet driver on the first line.
   WINPKT is needed either way.

   Reboot, and check that the packet driver loads without an error.


2. INSTALL

   In Windows, run A:\SETUP.EXE, then restart Windows.

   The Network Monitor starts as an icon. Open it to check that it says
   "Connected" and shows an IP address. Use its Settings button if you do
   not have DHCP.

   If you have another TCP/IP program such as Trumpet Winsock, close it
   first and stop it starting with Windows.


3. TEST (needs an Internet connection)

   Run these from A:\TESTS, in this order.

       FETCH.EXE       fetches a web page
       HELPTEST.EXE    should pass 18 of 18
       SERVTEST.EXE    should pass 16 of 16
       ASYNCTST.EXE    should pass 26 of 26
       MORETEST.EXE    should pass 31 of 31


IF SOMETHING GOES WRONG

   Write down the exact error message, and what the Network Monitor shows.
