"""Upload trace-agent rules. usage: rules.py <file|-> ('-' removes them)"""
import ftplib, sys
f = ftplib.FTP(); f.connect("192.168.0.12", 2121, 10); f.login(); f.cwd("/user/temp")
if sys.argv[1] == "-": print(f.sendcmd("DELE rec_rules"))
else: print(f.storbinary("STOR rec_rules", open(sys.argv[1], "rb")))
