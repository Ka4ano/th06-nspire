#include "nsp_inflate.h"

#include <cstring>

namespace
{

struct BitReader
{
    const unsigned char *in;
    std::size_t len;
    std::size_t pos;
    unsigned int bitBuf;
    int bitCnt;
    bool error;

    void init(const unsigned char *data, std::size_t size)
    {
        in = data;
        len = size;
        pos = 0;
        bitBuf = 0;
        bitCnt = 0;
        error = false;
    }

    int bit()
    {
        if (bitCnt == 0)
        {
            if (pos >= len)
            {
                error = true;
                return 0;
            }
            bitBuf = in[pos++];
            bitCnt = 8;
        }
        int value = (int)(bitBuf & 1u);
        bitBuf >>= 1;
        bitCnt--;
        return value;
    }

    unsigned int bits(int count)
    {
        unsigned int value = 0;
        for (int i = 0; i < count; i++)
        {
            value |= (unsigned int)bit() << i;
        }
        return value;
    }
};

struct Huffman
{
    short count[16];
    short symbol[320];
};

int BuildHuffman(Huffman *h, const short *lengths, int n)
{
    for (int len = 0; len < 16; len++)
    {
        h->count[len] = 0;
    }
    for (int i = 0; i < n; i++)
    {
        h->count[lengths[i]]++;
    }
    if (h->count[0] == n)
    {
        return 0;
    }

    short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
    {
        offs[len + 1] = (short)(offs[len] + h->count[len]);
    }
    for (int i = 0; i < n; i++)
    {
        if (lengths[i] != 0)
        {
            h->symbol[offs[lengths[i]]++] = (short)i;
        }
    }
    return 0;
}

int DecodeSymbol(BitReader *br, const Huffman *h)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len < 16; len++)
    {
        code |= br->bit();
        int count = h->count[len];
        if (code - count < first)
        {
            return h->symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
        if (br->error)
        {
            return -1;
        }
    }
    return -1;
}

struct Inflater
{
    BitReader br;
    unsigned char *out;
    std::size_t outCap;
    std::size_t outPos;
};

bool PutByte(Inflater *st, unsigned char value)
{
    if (st->outPos >= st->outCap)
    {
        return false;
    }
    st->out[st->outPos++] = value;
    return true;
}

bool InflateBlockData(Inflater *st, const Huffman *lit, const Huffman *dist)
{
    static const short kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                          31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                           2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const short kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                         6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

    while (true)
    {
        int symbol = DecodeSymbol(&st->br, lit);
        if (symbol < 0)
        {
            return false;
        }
        if (symbol < 256)
        {
            if (!PutByte(st, (unsigned char)symbol))
            {
                return false;
            }
        }
        else if (symbol == 256)
        {
            return !st->br.error;
        }
        else
        {
            symbol -= 257;
            if (symbol >= 29)
            {
                return false;
            }
            unsigned int length = (unsigned int)kLengthBase[symbol] + st->br.bits(kLengthExtra[symbol]);
            int distSym = DecodeSymbol(&st->br, dist);
            if (distSym < 0 || distSym >= 30)
            {
                return false;
            }
            std::size_t distance = (std::size_t)kDistBase[distSym] + st->br.bits(kDistExtra[distSym]);
            if (distance > st->outPos)
            {
                return false;
            }
            for (unsigned int i = 0; i < length; i++)
            {
                if (!PutByte(st, st->out[st->outPos - distance]))
                {
                    return false;
                }
            }
        }
    }
}

bool InflateStored(Inflater *st)
{
    st->br.bitCnt = 0;
    if (st->br.pos + 4 > st->br.len)
    {
        return false;
    }
    unsigned int len = (unsigned int)st->br.in[st->br.pos] | ((unsigned int)st->br.in[st->br.pos + 1] << 8);
    unsigned int nlen = (unsigned int)st->br.in[st->br.pos + 2] | ((unsigned int)st->br.in[st->br.pos + 3] << 8);
    st->br.pos += 4;
    if ((len ^ 0xFFFFu) != nlen)
    {
        return false;
    }
    if (st->br.pos + len > st->br.len)
    {
        return false;
    }
    for (unsigned int i = 0; i < len; i++)
    {
        if (!PutByte(st, st->br.in[st->br.pos + i]))
        {
            return false;
        }
    }
    st->br.pos += len;
    return true;
}

bool InflateFixed(Inflater *st)
{
    static Huffman lit;
    static Huffman dist;
    static bool built;

    if (!built)
    {
        short lengths[288];
        int i = 0;
        for (; i < 144; i++)
        {
            lengths[i] = 8;
        }
        for (; i < 256; i++)
        {
            lengths[i] = 9;
        }
        for (; i < 280; i++)
        {
            lengths[i] = 7;
        }
        for (; i < 288; i++)
        {
            lengths[i] = 8;
        }
        BuildHuffman(&lit, lengths, 288);
        for (i = 0; i < 30; i++)
        {
            lengths[i] = 5;
        }
        BuildHuffman(&dist, lengths, 30);
        built = true;
    }
    return InflateBlockData(st, &lit, &dist);
}

bool InflateDynamic(Inflater *st)
{
    static const short kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    short lengths[320];
    Huffman lit;
    Huffman dist;

    unsigned int nlen = st->br.bits(5) + 257;
    unsigned int ndist = st->br.bits(5) + 1;
    unsigned int ncode = st->br.bits(4) + 4;
    if (nlen > 286 || ndist > 30)
    {
        return false;
    }

    for (int i = 0; i < 19; i++)
    {
        lengths[i] = 0;
    }
    for (unsigned int i = 0; i < ncode; i++)
    {
        lengths[kOrder[i]] = (short)st->br.bits(3);
    }
    BuildHuffman(&lit, lengths, 19);

    unsigned int index = 0;
    while (index < nlen + ndist)
    {
        int symbol = DecodeSymbol(&st->br, &lit);
        if (symbol < 0)
        {
            return false;
        }
        if (symbol < 16)
        {
            lengths[index++] = (short)symbol;
        }
        else
        {
            short value = 0;
            unsigned int repeat;
            if (symbol == 16)
            {
                if (index == 0)
                {
                    return false;
                }
                value = lengths[index - 1];
                repeat = 3 + st->br.bits(2);
            }
            else if (symbol == 17)
            {
                repeat = 3 + st->br.bits(3);
            }
            else
            {
                repeat = 11 + st->br.bits(7);
            }
            if (index + repeat > nlen + ndist)
            {
                return false;
            }
            while (repeat--)
            {
                lengths[index++] = value;
            }
        }
    }

    if (lengths[256] == 0)
    {
        return false;
    }

    BuildHuffman(&lit, lengths, (int)nlen);
    BuildHuffman(&dist, lengths + nlen, (int)ndist);

    return InflateBlockData(st, &lit, &dist);
}

} // namespace

bool NspZlibDecompress(const unsigned char *src, std::size_t srcLen, unsigned char *dst, std::size_t dstCap,
                       std::size_t *dstLen)
{
    if (src == NULL || srcLen < 6 || dst == NULL || dstCap == 0)
    {
        return false;
    }

    /* zlib header: CMF/FLG; CM must be 8 (deflate), no preset dictionary. */
    if ((src[0] & 0x0F) != 8 || (src[1] & 0x20) != 0)
    {
        return false;
    }

    Inflater st;
    st.out = dst;
    st.outCap = dstCap;
    st.outPos = 0;
    st.br.init(src + 2, srcLen - 2);

    bool last = false;
    while (!last)
    {
        last = st.br.bit() != 0;
        int type = (int)st.br.bits(2);
        bool ok;
        if (type == 0)
        {
            ok = InflateStored(&st);
        }
        else if (type == 1)
        {
            ok = InflateFixed(&st);
        }
        else if (type == 2)
        {
            ok = InflateDynamic(&st);
        }
        else
        {
            ok = false;
        }
        if (!ok)
        {
            return false;
        }
    }

    if (dstLen != NULL)
    {
        *dstLen = st.outPos;
    }
    return true;
}
