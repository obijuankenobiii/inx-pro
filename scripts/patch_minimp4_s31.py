"""Allow Metalio to disable minimp4's large per-sample timestamp tables."""

from pathlib import Path

Import("env")


if env.subst("$PIOENV") not in ("metalio", "simulator"):
    Return()


header = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env.subst("$PIOENV") / "minimp4" / "minimp4.h"
if not header.exists():
    print(f"[MINIMP4-S31] missing: {header}")
else:
    text = header.read_text()
    original = text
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
    if text != original:
        header.write_text(text)
        print("[MINIMP4-S31] applied Metalio parser optimizations")
    else:
        print("[MINIMP4-S31] parser optimizations already applied")
