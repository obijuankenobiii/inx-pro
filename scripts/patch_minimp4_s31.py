"""Allow Metalio to disable minimp4's large per-sample timestamp tables."""

from pathlib import Path
import re

Import("env")


if env.subst("$PIOENV") not in ("metalio", "simulator"):
    Return()


header = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env.subst("$PIOENV") / "minimp4" / "minimp4.h"
if not header.exists():
    print(f"[MINIMP4-S31] missing: {header}")
else:
    text = header.read_text()
    original = text
    # Older cached headers can contain nested timestamp guards. A compact
    # default inside any of them disappears with -DMP4D_TIMESTAMPS_SUPPORTED=0.
    # Repair the default independently of whether the parser was patched before.
    compact_default = "#ifndef MP4D_COMPACT_STSZ\n#define MP4D_COMPACT_STSZ 1\n#endif\n"
    text = re.sub(
        r"(?m)^[ \t]*#[ \t]*ifndef[ \t]+MP4D_COMPACT_STSZ[ \t]*\r?\n"
        r"[ \t]*#[ \t]*define[ \t]+MP4D_COMPACT_STSZ[ \t]+1[ \t]*\r?\n"
        r"[ \t]*#[ \t]*endif[^\r\n]*\r?\n",
        "", text,
    )
    include_guard = "#define MINIMP4_H\n"
    assert include_guard in text, "minimp4 include guard changed"
    text = text.replace(include_guard, include_guard + compact_default, 1)
    if "#ifndef MP4D_TIMESTAMPS_SUPPORTED" not in text:
      text = text.replace(
        "#define MP4D_TIMESTAMPS_SUPPORTED 1",
        "#ifndef MP4D_TIMESTAMPS_SUPPORTED\n#define MP4D_TIMESTAMPS_SUPPORTED 1\n#endif",
        1,
    )
    bulk_helper = """static int minimp4_read_bytes(MP4D_demux_t *mp4, unsigned char *buffer, size_t bytes,
                                   boxsize_t *payload_bytes, int *eof_flag)
{
    if (*payload_bytes < bytes)
    {
        *eof_flag = 1;
        return 0;
    }
    if (mp4->read_callback(mp4->read_pos, buffer, bytes, mp4->token))
    {
        *eof_flag = 1;
        return 0;
    }
    mp4->read_pos += bytes;
    *payload_bytes -= bytes;
    return 1;
}

"""
    read_payload_marker = """/**
*   Skips given number of bytes.
"""
    if "static int minimp4_read_bytes(" not in text and read_payload_marker in text:
        text = text.replace(read_payload_marker, bulk_helper + read_payload_marker, 1)

    sample_loop = """                for (i = 0; i < tr->sample_count; i++)
                {
                    if (box_name == BOX_stsz)
                    {
                       tr->entry_size[i] = (sample_size?sample_size:READ(4));
                    } else
                    {
                        switch (sample_size & 0xFF)
                        {
                        case 16:
                            tr->entry_size[i] = READ(2);
                            break;
                        case  8:
                            tr->entry_size[i] = READ(1);
                            break;
                        case  4:
                            if (i & 1)
                            {
                                tr->entry_size[i] = size & 15;
                            } else
                            {
                                size = READ(1);
                                tr->entry_size[i] = (size >> 4);
                            }
                            break;
                        default:
                            // Unknown field size: treat the sample as empty rather
                            // than leave entry_size[i] uninitialized (CWE-908).
                            tr->entry_size[i] = 0;
                            break;
                        }
                    }
                }
"""
    bulk_sample_loop = """                if (box_name == BOX_stsz && sample_size == 0)
                {
                    enum { MINIMP4_STSZ_READ_BYTES = 64 * 1024 };
                    unsigned char *stsz_bytes = (unsigned char*)malloc(MINIMP4_STSZ_READ_BYTES);
                    if (!stsz_bytes)
                        RETURN_ERROR("out of memory");
                    for (i = 0; i < tr->sample_count; )
                    {
                        unsigned entries = MINIMP4_STSZ_READ_BYTES / 4;
                        if (entries > tr->sample_count - i)
                            entries = tr->sample_count - i;
                        if (!minimp4_read_bytes(mp4, stsz_bytes, (size_t)entries * 4,
                                                &payload_bytes, &eof_flag))
                        {
                            free(stsz_bytes);
                            RETURN_ERROR("truncated stsz table");
                        }
                        for (unsigned entry = 0; entry < entries; ++entry)
                        {
                            const unsigned char *p = stsz_bytes + entry * 4;
                            tr->entry_size[i++] = ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
                                                  ((unsigned)p[2] << 8) | (unsigned)p[3];
                        }
                    }
                    free(stsz_bytes);
                }
                else
                {
""" + sample_loop + """                }
"""
    if sample_loop in text and "MINIMP4_STSZ_READ_BYTES" not in text:
        text = text.replace(sample_loop, bulk_sample_loop, 1)
    # Long AAC books retain millions of 32-bit packet sizes. Compact only
    # after a successful parse, in place, when every value fits losslessly.
    # MP4D_close still owns/frees the original allocation normally.
    if "MP4D_compact_sample_sizes" not in text:
        field = "    unsigned *entry_size;"
        assert field in text, "minimp4 sample-size field changed"
        text = text.replace(field, field + "\n    unsigned entry_size_is_u16;", 1)
        declaration = "void MP4D_close(MP4D_demux_t *mp4);"
        assert declaration in text, "minimp4 close declaration changed"
        text = text.replace(declaration,
            "size_t MP4D_compact_sample_sizes(MP4D_demux_t *mp4, unsigned ntrack);\n" + declaration, 1)
        marker = "MP4D_file_offset_t MP4D_frame_offset(const MP4D_demux_t *mp4, unsigned ntrack,"
        implementation = r'''static unsigned mp4d_entry_size(const MP4D_track_t *tr, unsigned sample)
{
    if (tr->entry_size_is_u16)
    {
        uint16_t size;
        memcpy(&size, (const unsigned char*)tr->entry_size + sample * sizeof(size), sizeof(size));
        return size;
    }
    return tr->entry_size[sample];
}

size_t MP4D_compact_sample_sizes(MP4D_demux_t *mp4, unsigned ntrack)
{
    if (!mp4 || ntrack >= mp4->track_count || sizeof(unsigned) != 4) return 0;
    MP4D_track_t *tr = mp4->track + ntrack;
    if (!tr->entry_size || tr->sample_count < 1024 || tr->entry_size_is_u16) return 0;
    for (unsigned i = 0; i < tr->sample_count; ++i)
        if (tr->entry_size[i] > UINT16_MAX) return 0;
    for (unsigned i = 0; i < tr->sample_count; ++i)
    {
        const uint16_t size = (uint16_t)tr->entry_size[i];
        memcpy((unsigned char*)tr->entry_size + i * sizeof(size), &size, sizeof(size));
    }
    tr->entry_size_is_u16 = 1;
    const size_t bytes = (size_t)tr->sample_count * sizeof(uint16_t);
    void *smaller = realloc(tr->entry_size, bytes);
    if (!smaller) return 0; /* The larger allocation still owns valid packed data. */
    tr->entry_size = (unsigned*)smaller;
    return bytes;
}

'''
        assert marker in text, "minimp4 frame-offset definition changed"
        text = text.replace(marker, implementation + marker, 1)
        start = text.index(marker)
        end = text.index("void MP4D_close(", start)
        offsets = text[start:end]
        assert offsets.count("tr->entry_size[ns]") == 3, "minimp4 packet lookup changed"
        offsets = offsets.replace("tr->entry_size[ns]", "mp4d_entry_size(tr, ns)")
        text = text[:start] + offsets + text[end:]
    # Keep the peak allocation small as well as the final retained index.
    # AAC packets normally fit uint16. If a wider size is found, release the
    # narrow table before allocating the wide one and reread from its start.
    # This preserves arbitrary packet sizes without a temporary pair of tables.
    if "tr->entry_size_is_u16 = MP4D_COMPACT_STSZ" not in text:
        allocation = "                MALLOC(unsigned int*, tr->entry_size, (uint64_t)tr->sample_count*4);\n"
        old_table = allocation + bulk_sample_loop
        assert old_table in text, "minimp4 sample-size parser changed"
        compact_table = r'''                tr->entry_size_is_u16 = MP4D_COMPACT_STSZ && box_name == BOX_stsz && sample_size == 0;
                const unsigned entry_bytes = tr->entry_size_is_u16 ? sizeof(uint16_t) : sizeof(unsigned);
                if (tr->sample_count > MINIMP4_MAX_ALLOC_BYTES / entry_bytes)
                    RETURN_ERROR("sample-size table too large");
                MALLOC(unsigned int*, tr->entry_size, (size_t)tr->sample_count * entry_bytes);
                if (box_name == BOX_stsz && sample_size == 0)
                {
                    enum { MINIMP4_STSZ_READ_BYTES = 64 * 1024 };
                    unsigned char *stsz_bytes = (unsigned char*)malloc(MINIMP4_STSZ_READ_BYTES);
                    if (!stsz_bytes)
                        RETURN_ERROR("out of memory");
                    const MP4D_file_offset_t table_offset = mp4->read_pos;
                    const boxsize_t table_payload = payload_bytes;
                    for (i = 0; i < tr->sample_count; )
                    {
                        unsigned entries = MINIMP4_STSZ_READ_BYTES / 4;
                        if (entries > tr->sample_count - i)
                            entries = tr->sample_count - i;
                        if (!minimp4_read_bytes(mp4, stsz_bytes, (size_t)entries * 4,
                                                &payload_bytes, &eof_flag))
                        {
                            free(stsz_bytes);
                            RETURN_ERROR("truncated stsz table");
                        }
                        for (unsigned entry = 0; entry < entries; ++entry)
                        {
                            const unsigned char *p = stsz_bytes + entry * 4;
                            const unsigned value = ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
                                                   ((unsigned)p[2] << 8) | (unsigned)p[3];
                            if (tr->entry_size_is_u16 && value > UINT16_MAX)
                            {
                                free(tr->entry_size);
                                tr->entry_size = NULL;
                                tr->entry_size_is_u16 = 0;
                                if (tr->sample_count <= MINIMP4_MAX_ALLOC_BYTES / sizeof(unsigned))
                                    tr->entry_size = (unsigned*)minimp4_bounded_malloc((size_t)tr->sample_count * sizeof(unsigned));
                                if (!tr->entry_size)
                                {
                                    free(stsz_bytes);
                                    RETURN_ERROR("out of memory widening sample sizes");
                                }
                                mp4->read_pos = table_offset;
                                payload_bytes = table_payload;
                                i = 0;
                                break;
                            }
                            if (tr->entry_size_is_u16)
                            {
                                const uint16_t packed = (uint16_t)value;
                                memcpy((unsigned char*)tr->entry_size + (size_t)i * sizeof(packed), &packed, sizeof(packed));
                            }
                            else
                                tr->entry_size[i] = value;
                            ++i;
                        }
                    }
                    free(stsz_bytes);
                }
                else
                {
''' + sample_loop + '''                }
'''
        text = text.replace(old_table, compact_table, 1)
    if text != original:
        header.write_text(text)
        print("[MINIMP4-S31] applied Metalio parser optimizations")
    else:
        print("[MINIMP4-S31] parser optimizations already applied")
