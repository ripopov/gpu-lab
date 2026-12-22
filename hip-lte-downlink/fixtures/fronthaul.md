# LTED frequency-domain transport v1

Subset based on [ETSI TS 103 859 V7.0.2](https://www.etsi.org/deliver/etsi_ts/103800_103899/103859/07.00.02_60/ts_103859v070002p.pdf)
§3 slot definition, §§7.3.6, 7.4, 7.5 and 8.3, eCPRI v2.0 §§3.2.3
and 3.2.4.1/3. Category A, dedicated LTE endpoints, pre-precoded,
uncompressed static 16-bit. No live timing or interoperability claim.

Ethernet II MTU 1500 without VLAN or FCS, destination 02:00:00:00:00:02,
source 02:00:00:00:00:01, type AEFE. Network order. One eCPRI v1
message per frame, no concatenation. PC_ID and RTC_ID equal output
index (0..3). Sequence per stream and plane starts at zero, increments
modulo 256 per packet across TTIs. E=1, subsequence 0.

Each TTI starts with one type 2 message per stream. DL version 1,
filter 0, frameId SFN mod 256, subframeId 0..9. One CUS slot per TTI,
slotId zero, symbols 0..13. Section type 1, ID 0, symbols 0 through 13,
all 100 PRBs and all REs, beam zero, no extensions. 22 zero Ethernet
padding bytes outside the payload length. Hand vector at SFN 0.0, port 0

    1002 0014 0000 0080 90000000 01010000 00000064 fffe0000

Each subsequent type 0 message addresses the same section by time, stream
and ID with a subset of 25 contiguous PRBs. Symbol, stream, region order.
First U header at 0.0 and first region at SFN 1023.9 symbol 13 (stream 0,
first TTI of a dump) respectively

    1000 04bc 0000 0080 90000000 00000019
    1000 04bc 0000 3480 90ff900d 00000019

Quantize each component by multiplying by 16384, round nearest ties
away from zero, saturate to signed 16-bit. I then Q, two's complement.
IQ data follows port/symbol/k order. Per stream 67200 IQ bytes plus 57
Ethernet headers of 14 bytes, 57 eCPRI headers of 8 bytes, 464 CUS
bytes and 22 padding bytes. Four streams yield 268800 IQ bytes per ms
(2.1504 Gbit/s), 4 C and 224 U frames.
