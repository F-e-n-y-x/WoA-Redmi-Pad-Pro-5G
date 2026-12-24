# PC-side test agent: bluetoothctl agent that answers "yes" to confirm/authorize prompts (tablet pairing tests only).
# Prompts end without a newline, so stdout is read in raw chunks, not lines. PID in /tmp/bt-yes-agent.pid (kill by PID only).
import subprocess, sys, time, re, os
open('/tmp/bt-yes-agent.pid', 'w').write(str(os.getpid()))
p = subprocess.Popen(['bluetoothctl'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
def send(s): p.stdin.write((s + '\n').encode()); p.stdin.flush()
for c in ['power on', 'agent on', 'default-agent', 'discoverable-timeout 0', 'discoverable on', 'pairable on']:
    send(c); time.sleep(0.5)
log = open('/tmp/bt-agent.log', 'a'); buf = ''
end = time.time() + float(sys.argv[1] if len(sys.argv) > 1 else 1800)
try:
    while time.time() < end:
        chunk = os.read(p.stdout.fileno(), 4096)
        if not chunk:
            break
        text = re.sub(r'\x1b\[[0-9;]*m', '', chunk.decode(errors='replace')); log.write(text); log.flush()
        buf = (buf + text)[-400:]
        if '(yes/no)' in buf:
            send('yes'); log.write('\n>> answered yes\n'); log.flush(); buf = ''
finally:
    p.terminate()
