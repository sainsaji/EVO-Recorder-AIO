"""Send a payload to the console's ELF loader. usage: send.py <elf> [ip]"""
import socket, sys
s = socket.create_connection((sys.argv[2] if len(sys.argv) > 2 else "192.168.0.12", 9021), 5)
s.sendall(open(sys.argv[1], "rb").read())
s.shutdown(socket.SHUT_WR)
