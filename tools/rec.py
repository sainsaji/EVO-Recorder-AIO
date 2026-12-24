"""Send one command to the recorder through the relay. usage: rec.py <command...>"""
import socket, sys
s = socket.create_connection(("192.168.0.12", 9788), 5); s.settimeout(25)
s.sendall((" ".join(sys.argv[1:]) + "\n").encode()); print(s.recv(4000).decode().strip())
