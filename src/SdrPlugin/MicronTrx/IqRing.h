/*
 * IqRing - lock-free ring buffer of I/Q float pairs.
 * One writer thread (USB reader) and one reader thread (audio callback).
 * Size must be a power of two.
 */

#ifndef IQRING_H
#define IQRING_H

#include <atomic>
#include <vector>
#include <cstring>

class IqRing
{
public:
    explicit IqRing(unsigned sizePow2 = 65536)
        : bufI(sizePow2), bufQ(sizePow2), size(sizePow2), mask(sizePow2 - 1), wr(0), rd(0) {}

    // Call only while neither thread is using the ring.
    void reset() { wr.store(0); rd.store(0); }

    unsigned capacity() const { return size; }

    // ---- writer side ----
    unsigned freeSpace() const
    {
        return size - (wr.load(std::memory_order_relaxed) - rd.load(std::memory_order_acquire));
    }
    void push(float i, float q)         // caller checks freeSpace() first
    {
        unsigned w = wr.load(std::memory_order_relaxed);
        bufI[w & mask] = i;
        bufQ[w & mask] = q;
        wr.store(w + 1, std::memory_order_release);
    }

    // ---- reader side ----
    unsigned available() const
    {
        return wr.load(std::memory_order_acquire) - rd.load(std::memory_order_relaxed);
    }
    void pop(float *pI, float *pQ, unsigned n)   // n <= available()
    {
        unsigned r = rd.load(std::memory_order_relaxed);
        for (unsigned k = 0; k < n; k++, r++)
        {
            pI[k] = bufI[r & mask];
            pQ[k] = bufQ[r & mask];
        }
        rd.store(r, std::memory_order_release);
    }
    void skip(unsigned n)                         // n <= available()
    {
        rd.store(rd.load(std::memory_order_relaxed) + n, std::memory_order_release);
    }

private:
    std::vector<float> bufI, bufQ;
    unsigned size, mask;
    std::atomic<unsigned> wr, rd;
};

#endif // IQRING_H
