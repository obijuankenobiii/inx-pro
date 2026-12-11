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
    if text != original:
        header.write_text(text)
        print("[MINIMP4-S31] applied Metalio parser optimizations")
    else:
        print("[MINIMP4-S31] parser optimizations already applied")
