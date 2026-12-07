/* Netrani/SM7435 (ruan) IORT, generated from ruan-live.dts. NOT compiled (no iasl on this host): offsets hand-computed, verify with iasl.
 * SMMU: /soc/apps-smmu@15000000 reg 0x15000000+0x100000, qcom,qsmmu-v500 -> Model 3 (MMU-500), same base/span as Kodiak.
 * Global irq: first interrupts entry SPI 0x41 -> GSIV 0x61 (#global-interrupts=1). Context irqs: next 78 DT entries (qcom,num-context-banks-override=0x4e;
 *  DT lists 96, extra ignored), GSIV=SPI+32, DT type 4 = level-high -> flags 0. PMU irqs: none in DT -> count 0 (Kodiak had 9).
 * UFS0 = /soc/ufshc@1d84000 iommus <&apps_smmu 0x20 0x0>; USB0 = dwc3@a600000 iommus <&apps_smmu 0x80 0x0>; single mapping, mask 0.
 * Layout: SMMU @0x30 len 0x2BC; UFS0 @0x2EC len 0x3C; USB0 @0x328 len 0x3C; total 0x364. GUESS: cache coherency 1 (both nodes have dma-coherent in DT). */
[0004] Signature : "IORT"
[0004] Table Length : 00000364
[0001] Revision : 03
[0001] Checksum : 00
[0006] Oem ID : "QCOM  "
[0008] Oem Table ID : "QCOMEDK2"
[0004] Oem Revision : 00007435
[0004] Asl Compiler ID : "INTL"
[0004] Asl Compiler Revision : 20230628
[0004] Node Count : 00000003
[0004] Node Offset : 00000030
[0004] Reserved : 00000000

[0001] Type : 03
[0002] Length : 02BC
[0001] Revision : 03
[0004] Identifier : 00000000
[0004] Mapping Count : 00000000
[0004] Mapping Offset : 00000000
[0008] Base Address : 0000000015000000
[0008] Span : 0000000000100000
[0004] Model : 00000003
[0004] Flags (decoded below) : 00000000
   DVM Supported : 0
   Coherent Walk : 0
[0004] Global Interrupt Offset : 0000003C
[0004] Context Interrupt Count : 0000004E
[0004] Context Interrupt Offset : 0000004C
[0004] PMU Interrupt Count : 00000000
[0004] PMU Interrupt Offset : 000002BC
[0004] NSgIrpt : 00000061
[0004] NSgIrpt Flags (decoded below) : 00000000
   Edge Triggered : 0
[0004] NSgCfgIrpt : 00000000
[0004] NSgCfgIrpt Flags (decoded below) : 00000000
   Edge Triggered : 0
[0008] Context Interrupt : 0000000000000080
[0008] Context Interrupt : 00000000000002BE
[0008] Context Interrupt : 00000000000002BF
[0008] Context Interrupt : 0000000000000081
[0008] Context Interrupt : 0000000000000082
[0008] Context Interrupt : 0000000000000083
[0008] Context Interrupt : 0000000000000084
[0008] Context Interrupt : 0000000000000085
[0008] Context Interrupt : 0000000000000086
[0008] Context Interrupt : 0000000000000087
[0008] Context Interrupt : 0000000000000088
[0008] Context Interrupt : 0000000000000089
[0008] Context Interrupt : 000000000000008A
[0008] Context Interrupt : 000000000000008B
[0008] Context Interrupt : 000000000000008C
[0008] Context Interrupt : 000000000000008D
[0008] Context Interrupt : 000000000000008E
[0008] Context Interrupt : 000000000000008F
[0008] Context Interrupt : 0000000000000090
[0008] Context Interrupt : 0000000000000091
[0008] Context Interrupt : 0000000000000092
[0008] Context Interrupt : 0000000000000093
[0008] Context Interrupt : 0000000000000094
[0008] Context Interrupt : 0000000000000095
[0008] Context Interrupt : 0000000000000096
[0008] Context Interrupt : 00000000000000D5
[0008] Context Interrupt : 00000000000000D6
[0008] Context Interrupt : 00000000000000D7
[0008] Context Interrupt : 00000000000000D8
[0008] Context Interrupt : 00000000000000D9
[0008] Context Interrupt : 00000000000000DA
[0008] Context Interrupt : 00000000000000DB
[0008] Context Interrupt : 00000000000000DC
[0008] Context Interrupt : 00000000000000DD
[0008] Context Interrupt : 00000000000000DE
[0008] Context Interrupt : 00000000000000DF
[0008] Context Interrupt : 00000000000000E0
[0008] Context Interrupt : 000000000000015B
[0008] Context Interrupt : 000000000000015C
[0008] Context Interrupt : 000000000000015D
[0008] Context Interrupt : 000000000000015E
[0008] Context Interrupt : 000000000000015F
[0008] Context Interrupt : 0000000000000160
[0008] Context Interrupt : 0000000000000161
[0008] Context Interrupt : 0000000000000162
[0008] Context Interrupt : 0000000000000163
[0008] Context Interrupt : 0000000000000164
[0008] Context Interrupt : 0000000000000165
[0008] Context Interrupt : 0000000000000166
[0008] Context Interrupt : 0000000000000167
[0008] Context Interrupt : 0000000000000168
[0008] Context Interrupt : 0000000000000169
[0008] Context Interrupt : 000000000000016A
[0008] Context Interrupt : 000000000000016B
[0008] Context Interrupt : 000000000000016C
[0008] Context Interrupt : 000000000000016D
[0008] Context Interrupt : 000000000000016E
[0008] Context Interrupt : 000000000000016F
[0008] Context Interrupt : 0000000000000170
[0008] Context Interrupt : 0000000000000171
[0008] Context Interrupt : 0000000000000172
[0008] Context Interrupt : 0000000000000173
[0008] Context Interrupt : 0000000000000174
[0008] Context Interrupt : 0000000000000175
[0008] Context Interrupt : 0000000000000176
[0008] Context Interrupt : 0000000000000177
[0008] Context Interrupt : 0000000000000178
[0008] Context Interrupt : 0000000000000179
[0008] Context Interrupt : 00000000000001AB
[0008] Context Interrupt : 00000000000001AC
[0008] Context Interrupt : 00000000000001AD
[0008] Context Interrupt : 00000000000001AE
[0008] Context Interrupt : 00000000000001AF
[0008] Context Interrupt : 00000000000001B0
[0008] Context Interrupt : 00000000000001B1
[0008] Context Interrupt : 00000000000001B2
[0008] Context Interrupt : 00000000000001B3
[0008] Context Interrupt : 00000000000001B4

[0001] Type : 01
[0002] Length : 003C
[0001] Revision : 04
[0004] Identifier : 00000000
[0004] Mapping Count : 00000001
[0004] Mapping Offset : 00000028
[0004] Node Flags : 00000000
[0008] Memory Properties : [IORT Memory Access Properties]
[0004] Cache Coherency : 00000001
[0001] Hints (decoded below) : 00
   Transient : 0
   Write Allocate : 0
   Read Allocate : 0
   Override : 0
[0002] Reserved : 0000
[0001] Memory Flags (decoded below) : 00
   Coherency : 0
   Device Attribute : 0
   Ensured Coherency of Accesses : 0
[0001] Memory Size Limit : 30
[0003] Device Name : "\_S"  /* iasl 20250404 keeps only 3 chars of this field; rest of "\_SB.UFS0" is emitted below as raw bytes */
[0008] Padding : 42 2E 55 46 53 30 00 00
[0004] Input base : 00000000
[0004] ID Count : 00000000
[0004] Output Base : 00000020
[0004] Output Reference : 00000030
[0004] Flags (decoded below) : 00000000
   Single Mapping : 0

[0001] Type : 01
[0002] Length : 003C
[0001] Revision : 04
[0004] Identifier : 00000000
[0004] Mapping Count : 00000001
[0004] Mapping Offset : 00000028
[0004] Node Flags : 00000000
[0008] Memory Properties : [IORT Memory Access Properties]
[0004] Cache Coherency : 00000001
[0001] Hints (decoded below) : 00
   Transient : 0
   Write Allocate : 0
   Read Allocate : 0
   Override : 0
[0002] Reserved : 0000
[0001] Memory Flags (decoded below) : 00
   Coherency : 0
   Device Attribute : 0
   Ensured Coherency of Accesses : 0
[0001] Memory Size Limit : 30
[0003] Device Name : "\_S"  /* iasl 20250404 keeps only 3 chars of this field; rest of "\_SB.USB0" is emitted below as raw bytes */
[0008] Padding : 42 2E 55 53 42 30 00 00
[0004] Input base : 00000000
[0004] ID Count : 00000000
[0004] Output Base : 00000080
[0004] Output Reference : 00000030
[0004] Flags (decoded below) : 00000000
   Single Mapping : 0
