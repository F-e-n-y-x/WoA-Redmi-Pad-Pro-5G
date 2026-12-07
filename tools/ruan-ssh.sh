#!/bin/bash
exec sshpass -p ruan ssh -o StrictHostKeyChecking=accept-new -o UserKnownHostsFile=/DATA/tank/ruan-win/ssh/known_hosts -o ConnectTimeout=8 -o PubkeyAuthentication=no -o PreferredAuthentications=password,keyboard-interactive -o LogLevel=ERROR ruan@${RUAN_IP:-192.168.10.110} "$@"
