#!/usr/bin/env python3
"""Readable dump of objects and events. Output contains game data: keep it local.

Usage: dump.py Mini Golf.exe outdir
Numbering: 1.5 object-specific codes (>=48 / <=-49) are Fusion 2.5 codes minus 32.
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mmf import App

OTYPE = {0: 'QuickBack', 1: 'Backdrop', 2: 'Active', 3: 'String', 6: 'Lives', 7: 'Counter',
         8: 'RTF', 32: 'KcBox', 33: 'File', 34: 'AssArray', 35: 'DirCalc', 36: 'WinCtrl',
         37: 'DMC2'}
SYS = {-1: 'System', -2: 'Sound', -3: 'Story', -4: 'Timer', -5: 'Create', -6: 'Input',
       -7: 'Player'}
COND_SYS = {
    (-1, -1): 'Always', (-1, -2): 'Never', (-1, -3): 'Compare', (-1, -6): 'Once',
    (-1, -7): 'NotAlways', (-1, -8): 'CompareGlobal', (-1, -10): 'GroupStart',
    (-1, -11): 'GroupEnd', (-1, -16): 'OnLoop', (-2, -5): 'MusicFinished',
    (-3, -1): 'StartOfFrame', (-3, -4): 'EndOfApp', (-3, -6): 'IsLadderAt',
    (-4, -2): 'TimerLess?', (-6, -1): 'KeyPressed', (-6, -2): 'KeyDown',
    (-6, -8): 'WhileMousePressed', (-7, -3): 'CompareLives'}
COND_OBJ = {-1: 'AnimFrame', -2: 'AnimFinished', -3: 'AnimPlaying', -4: 'Overlaps',
            -8: 'FacingDir', -10: 'OutsidePlayfield', -15: 'CompareSpeed', -16: 'CompareY',
            -17: 'CompareX', -23: 'OverlapsBackdrop', -24: 'FlagOff', -25: 'FlagOn',
            -27: 'CompareAlt', -30: 'ObjectsInZone', -32: 'CompareCount', -34: 'PickRandom'}
ACT_SYS = {
    (-1, 0): 'Skip', (-1, 3): 'SetGlobal', (-1, 4): 'SubGlobal', (-1, 6): 'ActivateGroup',
    (-1, 7): 'DeactivateGroup', (-1, 14): 'StartLoop', (-2, 0): 'PlaySample',
    (-2, 3): 'StopMusic', (-3, 2): 'JumpToFrame', (-3, 4): 'EndApp', (-3, 5): 'RestartApp',
    (-3, 7): 'CenterDisplay', (-3, 8): 'CenterX', (-3, 9): 'CenterY', (-5, 0): 'Create',
    (-6, 0): 'HideCursor', (-6, 1): 'ShowCursor', (-7, 1): 'SetLives'}
ACT_OBJ = {1: 'SetPosition', 2: 'SetX', 3: 'SetY', 4: 'Stop', 5: 'Start', 6: 'SetSpeed',
           7: 'SetMaxSpeed', 14: 'LookAt', 17: 'ForceAnim', 23: 'SetDirection',
           24: 'Destroy', 26: 'Hide', 27: 'Show', 28: 'Flash', 31: 'SetAlt', 32: 'AddAlt',
           33: 'SubAlt', 34: 'SpreadValue', 35: 'FlagSet', 36: 'FlagClear',
           37: 'FlagToggle', 38: 'SetInk', 39: 'SetSemiTrans', 40: 'ForceFrame',
           41: 'RestoreFrame'}
ACT_TYPED = {(2, 48): 'PasteIntoBackground', (2, 49): 'BringToFront', (2, 50): 'BringToBack',
             (7, 48): 'CtrSet', (7, 49): 'CtrAdd', (7, 50): 'CtrSub'}
OPS = {2: '+', 4: '-', 6: '*', 8: '/', 10: 'mod', 12: '^', 14: 'and', 16: 'or', 18: 'xor'}
EXP_SYS = {(-1, 1): 'Random', (-1, 4): 'Str$', (-1, 10): 'Sin', (-1, 11): 'Cos',
           (-3, 2): 'XLeftFrame', (-3, 3): 'XRightFrame', (-3, 4): 'YTopFrame',
           (-3, 5): 'YBottomFrame', (-3, 7): 'FrameHeight', (-3, 8): 'CurrentFrame',
           (-5, 0): 'TotalObjects', (-6, 0): 'XMouse', (-6, 1): 'YMouse'}
EXP_OBJ = {1: 'Y', 2: 'AnimFrame', 3: 'Speed', 6: 'Dir', 7: 'Left', 9: 'Top', 11: 'X',
           13: 'Flag', 16: 'Alt'}
CMP = ['==', '!=', '<=', '<', '>=', '>']


def main(path, out):
    app = App(path)
    os.makedirs(out, exist_ok=True)

    def oname(oid, t=None):
        if oid & 0x8000:
            return 'Qual%d:%s' % (oid & 0x7FFF, OTYPE.get(t, t))
        o = app.objects.get(oid)
        return '%s#%d' % (o['name'] or OTYPE.get(o['type']), oid) if o else '?%d' % oid

    def expr(toks):
        s = []
        for k in toks:
            t, n = k['t'], k['n']
            if t == 0:
                s.append(' %s ' % OPS.get(n, 'op%d' % n))
            elif t == -1 and n == 0:
                s.append(str(k['int']))
            elif t == -1 and n == 3:
                s.append(repr(k['str']))
            elif t == -1 and n == 23:
                s.append('%g' % k['float'])
            elif t == -1 and n == 255:
                s.append('(')
            elif t == -1 and n == 254:
                s.append(')')
            elif t == -1 and n == 253:
                s.append(', ')
            elif t >= 2:
                nm = EXP_OBJ.get(n, 'exp%d' % n) if n < 48 else 'ext%d' % n
                if n == 16:
                    nm = 'Alt' + chr(65 + k.get('extra', 0))
                elif n == 13:
                    nm = 'Flag('
                s.append('%s.%s' % (oname(k['obj'], t), nm))
            else:
                nm = EXP_SYS.get((t, n), 'x%d,%d' % (t, n))
                if (t, n) in ((-1, 1), (-1, 4), (-1, 10), (-1, 11)):
                    nm += '('
                s.append(nm)
        return ''.join(s)

    def param(q):
        t = q['type']
        if 'expr' in q:
            return ('%s ' % CMP[q['cmp']] if t in (23, 46) else '') + expr(q['expr'])
        if t == 1:
            return 'obj ' + oname(q['obj'], q['otype'])
        if t == 2:
            return '%dms' % q['ms']
        if t in (6, 7):
            return 'sample %d %r f%d' % (q['handle'], q['name'], q['sflags'])
        if t in (9, 16, 18):
            s = 'at(%d,%d)' % (q['x'], q['y'])
            if q['parent'] != 0xFFFF:
                s += ' rel %s pf%d' % (oname(q['parent'], q['parenttype']), q['pflags'])
            s += ' dir%d sl%d lay%d' % (q['dir'], q['slope'], q['layer'])
            if t != 16:
                s = 'new %s %s inst%d' % (oname(q['obj']), s, q['instance'])
            return s
        if t == 10:
            return 'anim/short %d' % q['value']
        if t == 14:
            return 'key 0x%02x' % q['key']
        if t == 26:
            i = q['item']
            return 'frame item %d -> %d' % (i, app.item_table[i])
        if t == 29:
            return 'dirs %08x' % q['mask']
        if t == 38:
            return 'group %d %r flags %d' % (q['id'], q['name'], q['gflags'])
        if t == 39:
            return 'groupptr %d' % q['id']
        if t == 19:
            return 'zone %s' % (q['zone'],)
        if t == 49:
            return 'global %d' % q['index']
        if t == 50:
            return 'alt%s' % chr(65 + q['index'])
        return 'p%d %s' % (t, q['raw'].hex())

    def ace(a, cond):
        t, n = a['t'], a['n']
        if t < 0:
            tbl = COND_SYS if cond else ACT_SYS
            s = '%s.%s' % (SYS[t], tbl.get((t, n), 'op%d' % n))
        else:
            common = COND_OBJ if cond else ACT_OBJ
            if not cond and (t, n) in ACT_TYPED:
                nm = ACT_TYPED[(t, n)]
            elif cond and t == 7 and n == -49:
                nm = 'CtrCompare'
            elif abs(n) < 48:
                nm = common.get(n, 'op%d' % n)
            else:
                nm = 'ext%d' % n
            s = '%s.%s' % (oname(a['obj'], t), nm)
        if cond and a['flags2'] & 1:
            s = 'NOT ' + s
        s += '(%s)' % '; '.join(param(q) for q in a['params'])
        if a['flags'] or a['flags2'] & ~1 or a['list'] not in (0,):
            s += ' {f%d,%d L%d d%d}' % (a['flags'], a['flags2'], a['list'], a['def'])
        return s

    with open(os.path.join(out, 'objects.txt'), 'w') as f:
        for k in sorted(app.objects):
            o = app.objects[k]
            f.write('#%d %s %r ink=%d/%04x' % (k, OTYPE.get(o['type'], o['type']), o['name'],
                                              o['ink'], o['inkflags']))
            for key in ('obstacle', 'colmode', 'w', 'h', 'fill', 'shape', 'image', 'flags',
                        'oeflags', 'qualifiers', 'values', 'initial', 'minimum', 'maximum',
                        'display', 'digits', 'paragraphs', 'movement', 'editdata'):
                if key in o:
                    v = o[key]
                    f.write(' %s=%s' % (key, v.hex() if isinstance(v, bytes) else v))
            f.write('\n')
            for a, dirs in sorted(o.get('anims', {}).items()):
                for d, x in sorted(dirs.items()):
                    f.write('    anim %d dir %d speed %d-%d repeat %d back %d frames %s\n'
                            % (a, d, x['min'], x['max'], x['repeat'], x['back'], x['frames']))
    for i, fr in enumerate(app.frames):
        with open(os.path.join(out, 'frame%02d.txt' % i), 'w') as f:
            f.write('frame %d %r %dx%d bg %s flags %04x\n' % (i, fr['name'], fr['w'], fr['h'],
                                                           fr['bg'].hex(), fr['flags']))
            f.write('event header %s\n' % fr['events']['header'].hex(' '))
            for p, rows in enumerate(fr['events']['programs']):
                f.write('\n==== program %d (%d rows)\n' % (p, len(rows)))
                for r in rows:
                    f.write('[%d f%04x %s]\n' % (r['line'], r['flags'], r['head'][4:].hex()))
                    for c in r['conds']:
                        f.write('  IF %s\n' % ace(c, True))
                    for c in r['acts']:
                        f.write('    -> %s\n' % ace(c, False))
            f.write('\n==== placed\n')
            for pl in fr['placed']:
                if app.objects[pl['obj']]['type'] > 1:
                    f.write('  inst %d %s at %d,%d link %x\n' % (pl['iid'], oname(pl['obj']),
                                                              pl['x'], pl['y'], pl['link']))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
