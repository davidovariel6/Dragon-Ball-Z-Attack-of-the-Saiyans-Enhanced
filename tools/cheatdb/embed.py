#!/usr/bin/env python3
"""Developer tool: cuts the entries of this game (BRPP, BRPE) out of an R4 / Action Replay database (usrcheat.dat) and writes
src/app/cheats_db.c, so the game ships its codes and players never need the database.   usage: python tools/cheatdb/embed.py <usrcheat.dat>"""
import os, struct, sys
d = open(sys.argv[1], 'rb').read()
ents, p = [], 0x100
while True:
    gid = d[p:p + 4]; crc, off = struct.unpack('<IQ', d[p + 4:p + 16])
    if not off: break
    ents.append((gid, crc, off)); p += 16
offs = sorted(e[2] for e in ents) + [len(d)]
out = ["/* Cheat codes of this game (EU BRPP, USA BRPE), cut out of a community R4 / Action Replay database by tools/cheatdb/embed.py. Generated: do not edit. */",
       "#include \"cheats.h\"", ""]
rows = []
for gid in (b'BRPP', b'BRPE'):
    e = [x for x in ents if x[0] == gid]
    if not e: sys.exit('no entry for %s' % gid)
    e = e[0]; blk = d[e[2]:min(o for o in offs if o > e[2])]
    name = gid.decode().lower()
    out.append("static const unsigned char db_%s[%d] = {" % (name, len(blk)))
    for i in range(0, len(blk), 24): out.append("  " + ",".join(str(b) for b in blk[i:i + 24]) + ",")
    out.append("};")
    rows.append('    { "%s", 0x%08XU, db_%s, sizeof db_%s },' % (gid.decode(), e[1], name, name))
out += ["", "const CheatBlock g_cheat_blocks[] = {"] + rows + ["    { 0, 0, 0, 0 }", "};", ""]
open(os.path.join(os.path.dirname(__file__), '..', '..', 'src', 'app', 'cheats_db.c'), 'w', newline='\n').write("\n".join(out))
