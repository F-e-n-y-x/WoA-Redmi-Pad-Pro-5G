/* ruanwddm_priv.h - private data shared by ruanwddm (KMD) and tools/wddmtest (user mode). MIT. */
#pragma once
#define RUAN_UMD_MAGIC        0x4E415552u   /* 'RUAN': DXGKQAITYPE_UMDRIVERPRIVATE dword 0, lets a D3DKMT client find this adapter */
#define RUAN_ALLOC_MAGIC      0x4C4C4152u   /* 'RALL': shared aperture segment (Segment 1) */
#define RUAN_ALLOC_VRAM_MAGIC 0x4D415256u   /* 'VRAM': dedicated 512 MiB VRAM segment (Segment 2) */
#define RUAN_ALLOC_DISP_MAGIC 0x50534944u   /* 'DISP': standard / display / shared surface (Segment 2 VRAM) */
#define RUAN_ALLOC_F_PRIMARY  0x00000001u

typedef struct { unsigned int Magic; unsigned int Size; } RUAN_ALLOC_PRIV;   /* CreateAllocation private data (bytes, rounded to 4 KiB) */

typedef struct {
    unsigned int Magic;                     /* RUAN_ALLOC_DISP_MAGIC */
    unsigned int Size;                      /* page-aligned byte size */
    unsigned int Width, Height, Pitch, Format;
    unsigned int Kind;                      /* D3DKMDT_STANDARDALLOCATION_TYPE or 5=UMD */
    unsigned int Flags;                     /* RUAN_ALLOC_F_* */
} RUAN_ALLOC_DISP;
