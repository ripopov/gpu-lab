# LTED v1 logical MAC replay

All offsets and lengths count octets. Unsigned little endian, packed without alignment.
File starts with 4c 54 45 44 (LTED), 01 00 (version), followed by one
cell record, then exactly the specified TTIs and EOF. Limit 256 MiB.
Every record has type u16 at 0, body length u16 at 2, file-wide consecutive
ID u32 from zero at 4, body at 8 and IEEE CRC32 (zlib, u32 over header
and body) immediately following. Offsets below are relative to body.
Fields are u16 unless marked. No optional extensions.

* 1 cell (8 bytes). PCI 0..503 at 0, ports 1/2/4 at 2, count 1..10240 u32 at 4.
  Version fixes FDD normal CP 100 PRB 15 kHz, TM1 for one port else TM2,
  normal PHICH Ng=1, unity channel gains.
* 2 TTI (12). Time 10 SFN + subframe at 0 (0..10239, increment modulo 10240
  even through idle TTIs), CFI 1..3 at 2, MIB u32 at 4 (low 24 bits,
  0xa80000 OR ((SFN >> 2) << 10)), HI count 0..104 at 8, grant count
  0..100 at 10. ID owns common channels.
* Next all type 3 HIs (6). Group 0..12, sequence 0..7, ACK 0/1 at 0,2,4.
* Then grant pairs. Type 4 (24) has next TB ID u32 at 0, unique C-RNTI
  1..65523 at 4, first PRB 0..99 at 6, count 1..100 at 8 (end <=100),
  MCS 0..28 at 10, HARQ process 0..7 at 12, NDI at 14, RV 0..3 at 16,
  CCE aggregation 1/2/4/8 at 18, first UE candidate CCE index at 20,
  TB octets 2..9422 at 22 per TS 36.213 Table 7.1.7.2.1-1.
  Localized format 1A, TPC 01. No PRB or CCE overlap.
* Immediately type 5 TB, exact octets, bit 7 first as for MIB.
  First use or NDI toggle starts RV0, otherwise identical TB per RNTI/process.

Annotated prefix for PCI 42, four ports, one TTI (CRC follows)

    4c544544 0100 | 0100 0800 00000000 | 2a00 0400 01000000
    magic    v1     cell size ID         PCI  ports count

## Bundled subframe

The four records start at byte offsets 6, 26, 50 and 86. Their IDs are
0 through 3. Record 1 specifies radio frame 0, subframe 2, CFI 2, no HI
and one grant. Record 2 addresses TB 3 for C-RNTI 4660, PRBs 0–99,
MCS 19, HARQ process 2, NDI 1, RV 0, aggregation 8 and CCE 24.
The 4,587 payload bytes begin at offset 94. The final four bytes hold
the TB record checksum. The complete file is 4,685 bytes.
