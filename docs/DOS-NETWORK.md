# The network of MS-DOS

A DOS program of the 90s went online in one of two ways: a network card with a
packet driver and a TCP/IP stack in the program itself (mTCP, Watt-32,
Arachne), or a modem on a COM port that dialed a number. Neo-DOS has both. The
card is in every machine unless you start it with `--no-network`; the modem is
there when you ask for it.

## The network card

An NE2000 at port 300h with IRQ 10. MS-DOS needs a packet driver for it, which
neither the installation disks nor Neo-DOS contain. With the one of Crynwr:

```bat
NE2000 0x60 10 0x300
```

Behind the card is a router in Neo-DOS itself (`tools/host_ethernet.h`), as in a
virtual machine behind NAT:

| Address | Is |
| --- | --- |
| 10.0.2.15 | the DOS machine, given by DHCP or BOOTP |
| 10.0.2.2 | the router; a connection to it reaches the computer Neo-DOS runs on |
| 10.0.2.3 | the name server (the host's own resolver, A records) |
| 255.255.255.0 | the mask |

Every other address is the internet. The router answers ARP for every
address but the machine's own, so a program set up by hand works with any
address and any gateway, and with any name server of 10.0.2.x or a real one
of the internet. TCP and UDP go out through sockets of the host; ICMP echo
is answered by the router for its own addresses and goes out where the host
allows a ping socket (macOS does; Linux where `net.ipv4.ping_group_range`
lets the user). Connections do not come in, and there is no IPv6.

## The modem

`--machine neo98_modem=com1` puts a Hayes modem on COM1; COM2 to COM4 work the
same way. Without the option there is none. It works like the WiFi modems with
Zimodem that DOS machines go online with today (`tools/host_modem.h`; the port's
16550 is in `tools/dosbox_pure_serial.inc`). The number it dials is a host and a
port:

| Command | Does |
| --- | --- |
| `ATDT bbs.example.org:23`, `ATD"host:port"` | connects to the port of the host (23 without one) |
| `ATDT192168001010` | twelve digits: the address 192.168.1.10, port 23 |
| `+++` (a second of quiet before and after) | back to command mode, the call stays |
| `ATO` | back to the call |
| `ATH`, DTR dropped (`&D2`) | hangs up |
| `ATZ`, `AT&F`, `ATE`, `ATV`, `ATQ`, `ATX`, `ATS`, `AT&C`, `AT&D`, `ATI` | as on a modem of the time |

Answers: `OK`, `CONNECT 38400` (the rate the program set; `CONNECT` alone
with `X0`), `NO CARRIER` when the other side hangs up, `BUSY` when nobody
listens on the port, `NO ANSWER` when nothing answers or the name is
unknown, `ERROR`; digits with `ATV0`. CTS and DSR are on, DCD while a call
stands (always with `&C0`). The bytes go across as they are, without telnet
translation (Zimodem's `ATS62=0`), and calls do not come in (`ATA`
answers `NO CARRIER`). A dial-up program that speaks PPP or SLIP to a
provider has nobody to speak it with: the modem connects to a host and a
port, nothing else.

## Programs

- **mTCP**: a file with `PACKETINT 0x60`, `SET MTCPCFG=` naming it, `DHCP`,
  then `HTGET`, `FTP`, `IRCJR`, `TELNET`.
- **Arachne**: load the packet driver first and choose "BOOTP or DHCP" in its
  Packet Wizard. It knows no HTTPS: pages made for old computers, such as
  `http://frogfind.com` or `http://68k.news`, work.
  When the first try of a page ends in "Can't open connection" and `R`
  loads it, the server refused Arachne's request: Arachne 1.99 ends its line
  `Connection: Keep-Alive` with a line feed alone, which a strict server
  answers with "400 Bad Request", and a reload leaves the line out.
  `HTTPKeepAlive No` in `ARACHNE.CFG`, or "Disable KeepAlive" on its network
  options, leaves it out always.
- **Terminal programs** (Telix, Telemate, Qmodem): `ATDT host:port` to a
  BBS that is reachable by telnet.

## Tests

- `tools/test_msdos_network.py`: the card and the modem on a machine that starts
  from a disk. It needs `nasm`, for its larger parts the installation disks, and
  for the last one a folder with a packet driver and mTCP in `NEO98_MSDOS_NET`.
- `tools/test_host_network_native.py`: the router frame by frame (DHCP,
  BOOTP, ARP, ICMP echo, DNS, UDP, TCP with lost segments, a reset for a closed
  port) and the modem command by command (dialing, `+++`, `ATO`, `ATH`,
  `BUSY`, `NO CARRIER`), against servers of the host.

## In the DOS boxes of the Windows part

The Windows code still in the repository ([WINDOWS-98.md](WINDOWS-98.md)) sets
the modem on the **Network** page of a DOS program's properties
(`src/x86_pif_options.cpp`). Instead of a card it has a built-in packet driver
(`neo98_packet_driver=0x60`, `tools/dosbox_pure_packet.inc`), which a machine
that starts MS-DOS from a disk does not use. `tools/test_dos_network_host.py`
tests both.
