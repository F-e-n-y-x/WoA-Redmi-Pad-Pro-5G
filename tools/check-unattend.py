#!/usr/bin/env python3
"""Offline checks of an unattend.xml for the ruan install (what can be checked without running Windows Setup).
usage: check-unattend.py unattend.xml   -> prints one line per check, exit 1 on any failure.
Catches the LTSC failure: ComputerName equal to an account name made 'net localgroup'-style adds fail with 0x8007056b."""
import sys
import xml.etree.ElementTree as ET

NS = {'u': 'urn:schemas-microsoft-com:unattend'}
WCM = '{http://schemas.microsoft.com/WMIConfig/2002/State}action'
# component -> passes where Microsoft documents it as valid (Unattended Windows Setup Reference)
VALID = {'Microsoft-Windows-Shell-Setup': {'specialize', 'oobeSystem', 'auditSystem', 'auditUser', 'offlineServicing', 'generalize'},
         'Microsoft-Windows-Deployment': {'specialize', 'auditSystem', 'auditUser', 'oobeSystem', 'generalize'},
         'Microsoft-Windows-International-Core': {'specialize', 'oobeSystem', 'auditSystem', 'auditUser'}}
BAD = []


def check(ok, msg):
    print(('OK   ' if ok else 'FAIL ') + msg)
    if not ok:
        BAD.append(msg)


def main(path):
    root = ET.parse(path).getroot()
    check(root.tag == '{%s}unattend' % NS['u'], 'root element is unattend in the unattend namespace')
    names, comp_name, admins = [], None, []
    for st in root.findall('u:settings', NS):
        p = st.get('pass')
        for c in st.findall('u:component', NS):
            n = c.get('name')
            check(c.get('processorArchitecture') == 'arm64', f'{p}/{n}: processorArchitecture arm64')
            check(c.get('publicKeyToken') == '31bf3856ad364e35' and c.get('language') == 'neutral', f'{p}/{n}: token/language')
            check(p in VALID.get(n, {p}), f'{p}/{n}: component valid in this pass')
            if n == 'Microsoft-Windows-Deployment' and c.find('u:RunSynchronous', NS) is not None:
                check(p in ('specialize', 'auditUser'), f'{p}: RunSynchronous only runs in specialize/auditUser')
            cn = c.find('u:ComputerName', NS)
            if cn is not None:
                comp_name = cn.text.strip()
            for la in c.iterfind('.//u:LocalAccount', NS):
                check(la.get(WCM) == 'add', 'LocalAccount wcm:action="add"')
                nm = la.findtext('u:Name', '', NS).strip(); names.append(nm)
                check(p == 'oobeSystem', f'LocalAccount {nm} in oobeSystem')
                if la.findtext('u:Group', '', NS).strip() == 'Administrators':
                    admins.append(nm)
            al = c.find('u:AutoLogon', NS)
            if al is not None:
                names.append(al.findtext('u:Username', '', NS).strip())
                check(al.findtext('u:Enabled', '', NS).strip() == 'true', 'AutoLogon enabled')
    check(comp_name is not None and 1 <= len(comp_name) <= 15 and comp_name.upper() != comp_name.lower() and
          all(ch.isalnum() or ch == '-' for ch in comp_name) and not comp_name.isdigit(), f'ComputerName {comp_name!r} is a valid NetBIOS name')
    for nm in names:
        check(comp_name is None or nm.casefold() != comp_name.casefold(), f'account {nm!r} differs from ComputerName {comp_name!r} (else 0x8007056b on group add)')
    check(len(admins) >= 1, f'admin LocalAccount(s): {admins}')
    return 1 if BAD else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
