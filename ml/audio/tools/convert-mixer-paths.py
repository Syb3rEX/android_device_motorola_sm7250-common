#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
"""Convert the stock (downstream) Motorola mixer_paths.xml to the mainline
kernel's ALSA controls. Every control is checked against a dump of the live
card (mixerdump TSV); controls or values that don't exist on mainline are
kept as XML comments with the reason.

usage: convert-mixer-paths.py <stock mixer_paths.xml> <ctl.tsv> <out.xml> <report.txt>
"""
import re, sys, xml.etree.ElementTree as ET

src, tsv, out, rep = sys.argv[1:5]

ctls = {}
for line in open(tsv):
    p = line.rstrip('\n').split('\t')
    if len(p) < 5:
        continue
    ctls[p[3]] = (p[1], int(p[2]), p[4])

RENAMES = [
    (r'RX_CDC_DMA_RX', 'RX_CODEC_DMA_RX'),
    (r'TX_CDC_DMA_TX', 'TX_CODEC_DMA_TX'),
    (r'VA_CDC_DMA_TX', 'VA_CODEC_DMA_TX'),
    (r'WSA_CDC_DMA_RX', 'WSA_CODEC_DMA_RX'),
    (r'^RX_EAR Mode$', 'RX_EAR Mode Switch'),
    (r'^RX_HPH_PWR_MODE$', 'RX_HPH PWR Mode'),
    # Voice (q6voice): "<port>_Voice Mixer VoiceMMode1" and
    # "VoiceMMode1_Tx Mixer <port>_MMode1"
    (r'_Voice Mixer ', ' Voice Mixer '),
    (r'^(VoiceMMode\d)_Tx Mixer (.*)_MMode\d$', r'\1 Capture Mixer \2'),
]

def rename(n):
    for a, b in RENAMES:
        n = re.sub(a, b, n)
    return n

def check(name, value):
    """-> (new_name, new_value, None) or (name, value, reason)"""
    n = rename(name)
    if n not in ctls:
        return name, value, 'no such control on mainline'
    typ, num, info = ctls[n]
    v = value
    if typ == 'ENUM':
        items = info.split('|')
        if v not in items:
            return n, v, 'enum value not on mainline (%s)' % info
    elif typ == 'BOOL':
        m = {'on': '1', 'off': '0', 'true': '1', 'false': '0'}
        v = m.get(v.lower(), v)
        if v not in ('0', '1'):
            return n, v, 'not a bool value'
    elif typ == 'INT':
        lo, hi = (int(x) for x in info.split('..'))
        try:
            if not lo <= int(v) <= hi:
                return n, v, 'out of range %s' % info
        except ValueError:
            return n, v, 'not an int value'
    return n, v, None

tree = ET.parse(src)
root = tree.getroot()
stats = {'kept': 0, 'renamed': 0, 'dropped': 0}
dropped = {}

def walk(elem, ctx):
    for i, child in enumerate(list(elem)):
        if child.tag == 'ctl':
            name, value = child.get('name'), child.get('value', '')
            n, v, why = check(name, value)
            if why:
                stats['dropped'] += 1
                dropped.setdefault(why if not why.startswith('enum') else 'enum value not on mainline', []).append((ctx, name, value, why))
                com = ET.Comment(' not on mainline (%s): <ctl name="%s" value="%s" /> ' % (why.split(' (')[0], name, value))
                elem.remove(child)
                elem.insert(i, com)
            else:
                stats['kept'] += 1
                if n != name or v != value:
                    stats['renamed'] += 1
                child.set('name', n)
                child.set('value', v)
        elif child.tag == 'path':
            walk(child, child.get('name'))

walk(root, '<defaults>')

# The mainline card (sm7250-motorola-nairo.dts) has one capture front end,
# MultiMedia2 (PCM1), and one TX back end, TX_CODEC_DMA_TX_3 fed by TX macro
# AIF1. Stock records on MultiMedia1 and puts the headset mic on AIF2/TX_4.
CARD_REWRITES = [
    (re.compile(r'^MultiMedia1 Mixer (.*)$'), r'MultiMedia2 Mixer \1'),
    (re.compile(r'^(MultiMedia2 Mixer )TX_CODEC_DMA_TX_[45]$'), r'\1TX_CODEC_DMA_TX_3'),
    (re.compile(r'^TX_AIF[23]_CAP Mixer (DEC\d)$'), r'TX_AIF1_CAP Mixer \1'),
    (re.compile(r'^(VoiceMMode1 Capture Mixer )TX_CODEC_DMA_TX_[45]$'), r'\1TX_CODEC_DMA_TX_3'),
]
for c in root.iter('ctl'):
    n = c.get('name')
    for rx, repl in CARD_REWRITES:
        n = rx.sub(repl, n)
    if n != c.get('name'):
        if n not in ctls:
            raise SystemExit('card rewrite produced unknown control: ' + n)
        c.set('name', n)
        stats['card'] = stats.get('card', 0) + 1

# Mainline opens the WCD938x SoundWire data ports with explicit switches,
# which downstream did implicitly. Derive them from the controls each path
# already sets.
PORT_RULES = [
    ('EAR_RDAC Switch', '1', ['HPHL Switch', 'CLSH Switch']),   # EAR via RDAC3 = RX1
    ('HPHL_RDAC Switch', '1', ['HPHL Switch', 'CLSH Switch']),
    ('HPHR_RDAC Switch', '1', ['HPHR Switch']),
    ('AUX_RDAC Switch', '1', ['LO Switch']),
] + [('ADC%d_MIXER Switch' % i, '1', ['ADC%d Switch' % i]) for i in range(1, 5)]

def add_ports(path):
    have = {c.get('name'): c.get('value') for c in path if c.tag == 'ctl'}
    add = []
    for trig, val, ports in PORT_RULES:
        if have.get(trig) == val:
            for port in ports:
                if port not in have and port not in add and port in ctls:
                    add.append(port)
    if add:
        path.append(ET.Comment(' mainline: WCD938x SoundWire ports for the controls above '))
        for port in add:
            ET.SubElement(path, 'ctl', name=port, value='1')
            stats['ports'] = stats.get('ports', 0) + 1

for path in root.iter('path'):
    add_ports(path)

# Mainline does not pass the TX macro decimator mask to the Q6AFE codec DMA
# port: the AFE reads DMA channels 0..n-1. Number the decimators of every
# capture path (includes expanded) from DEC0 per AIF, as the upstream sm8250
# UCM configs do.
DEC_CTL = re.compile(r'^(TX DEC|TX SMIC MUX|TX DMIC MUX|TX_DEC|DEC)(\d)( MUX| Volume|_BCS Switch|)$')
DEC_MIX = re.compile(r'^TX_AIF(\d)_CAP Mixer DEC(\d)$')
top_paths = [p_ for p_ in root if p_.tag == 'path']
paths_by_name = {p_.get('name'): p_ for p_ in top_paths}

def expanded_ctls(path, seen=()):
    for e in path:
        if e.tag == 'path':
            sub = paths_by_name.get(e.get('name'))
            if sub is not None and e.get('name') not in seen:
                yield from expanded_ctls(sub, seen + (e.get('name'),))
        elif e.tag == 'ctl':
            yield e

def dec_remap(path):
    per_aif = {}
    for c in expanded_ctls(path, (path.get('name'),)):
        m = DEC_MIX.match(c.get('name'))
        if m and c.get('value') == '1':
            per_aif.setdefault(int(m.group(1)), set()).add(int(m.group(2)))
    remap = {}
    for decs in per_aif.values():
        for i, d in enumerate(sorted(decs)):
            remap[d] = i
    return {d: i for d, i in remap.items() if d != i}

# A shared sub-path gets the remap of every path that expands it; they must agree.
owner_remap = {}
for path in top_paths:
    remap = dec_remap(path)
    for sub in [path] + [paths_by_name[e.get('name')] for e in path.iter('path')
                         if e.get('name') in paths_by_name]:
        prev = owner_remap.setdefault(sub.get('name'), remap)
        if prev != remap and any(DEC_CTL.match(c.get('name')) or DEC_MIX.match(c.get('name'))
                                 for c in sub if c.tag == 'ctl'):
            stats.setdefault('dec_conflicts', []).append(sub.get('name'))

for path in top_paths:
    remap = owner_remap.get(path.get('name'), {})
    hit = False
    for c in path:
        if c.tag != 'ctl':
            continue
        n = c.get('name')
        m = DEC_MIX.match(n)
        if m and int(m.group(2)) in remap:
            c.set('name', 'TX_AIF%s_CAP Mixer DEC%d' % (m.group(1), remap[int(m.group(2))])); hit = True
            continue
        m = DEC_CTL.match(n)
        if m and int(m.group(2)) in remap:
            c.set('name', m.group(1) + str(remap[int(m.group(2))]) + m.group(3)); hit = True
    if hit:
        path.insert(0, ET.Comment(' mainline: decimators renumbered %s (AFE reads DMA ch 0..n-1) ' %
                    ', '.join('DEC%d->DEC%d' % kv for kv in sorted(remap.items()))))
        stats['decs'] = stats.get('decs', 0) + 1
# Stock adds the microphone gain in the DSP (ACDB), which mainline Q6 does
# not apply: raise the decimator gain of the verified paths instead
# (TX_DECn Volume: 84 = 0 dB, 1 dB steps). +24 dB brings speech on the
# handset/back mic from about -36 to -6 dBFS peak.
GAIN_OVERRIDES = {
    'handset-mic': {'TX_DEC0 Volume': '108'},
    'speaker-mic': {'TX_DEC0 Volume': '108'},
}
for path in top_paths:
    for name, value in GAIN_OVERRIDES.get(path.get('name'), {}).items():
        if name not in ctls:
            raise SystemExit('gain override for unknown control: ' + name)
        found = [c for c in path if c.tag == 'ctl' and c.get('name') == name]
        for c in found:
            c.set('value', value)
        if not found:
            ET.SubElement(path, 'ctl', name=name, value=value)
        path.append(ET.Comment(' mainline: %s %s replaces the ACDB gain ' % (name, value)))
        stats['gain'] = stats.get('gain', 0) + 1

ET.indent(tree, space='    ')
with open(out, 'w') as f:
    f.write('<?xml version="1.0" encoding="ISO-8859-1"?>\n')
    f.write('<!-- Generated from the stock nairo mixer_paths.xml for the mainline kernel\n'
             '     by convert-mixer-paths.py; controls the mainline card does not have\n'
             '     are kept as comments. -->\n')
    f.write(ET.tostring(root, encoding='unicode'))
    f.write('\n')

with open(rep, 'w') as f:
    f.write('kept %(kept)d (of which renamed/rewritten %(renamed)d), dropped %(dropped)d, card rewrites %(card)d, port switches added %(ports)d, decimator paths renumbered %(decs)d, decimator conflicts %(conf)s, gain overrides %(gain)d\n' % dict(stats, gain=stats.get('gain', 0), card=stats.get('card', 0), ports=stats.get('ports', 0), decs=stats.get('decs', 0), conf=stats.get('dec_conflicts', 'none')))
    for why, items in sorted(dropped.items(), key=lambda x: -len(x[1])):
        names = sorted(set(i[1] for i in items))
        f.write('\n== %s: %d uses, %d names\n' % (why, len(items), len(names)))
        for n in names:
            f.write('   %s\n' % n)
print(open(rep).read().split('\n')[0])
