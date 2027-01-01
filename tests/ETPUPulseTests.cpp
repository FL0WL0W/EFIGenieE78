#include "ETPUPulse.h"
#include "ETPUTimeBase.h"
#include <cassert>
#include <iterator>

using namespace MPC5xxx::PulseCode;

// Decode the actual instruction words used by this function. This models
// thread-level register and match effects, not peripheral latency or pads.
namespace
{
    constexpr uint32_t mask = 0xffffff;
    struct Channel
    {
        bool queued = false;
        unsigned words = FrameWords;
        uint32_t frame[QueueWords(MaxFollowing)]{};
        uint32_t matchA = 0;
        uint32_t matchB = 0;
        bool armedA = false;
        bool armedB = false;
        bool pendingA = false;
        bool pendingB = false;

        void Run(unsigned entry, uint32_t capture = 0)
        {
            unsigned pc = Entry(entry, queued);
            uint32_t a = 0;
            uint32_t p = frame[0];
            bool negative = false;
            bool zero = false;
            for (unsigned i = 0; i < 180; ++i)
            {
                assert(pc >= Base && pc - Base < std::size(Code));
                const auto word = Code[pc++ - Base];
                const auto format = word >> 28;
                if (format == 15)
                {
                    assert((word & 0x0830001f) == 0x1f);
                    const auto condition = (word >> 22) & 31;
                    const bool test = condition == 1 ? negative : condition == 3 ? zero :
                        condition == 10 ? pendingA : condition == 11 ? pendingB : false;
                    if (test == bool(word & (1 << 19))) pc = (word >> 5) & 0x3fff;
                }
                else if (format == 12 || format == 13)
                {
                    const auto index = word & 127;
                    assert(index < words && (word & 0xf00) == 0xa00);
                    if (word & (1 << 20)) frame[index] = word & 128 ? p : 0;
                    else p = frame[index];
                }
                else if (format == 6 || format == 7)
                {
                    const auto src = (word >> 16) & 15;
                    const auto rhs = (word >> 21) & 7;
                    const auto dst = (word >> 12) & 15;
                    assert((word & 0x0c000818) == 0x0c000818);
                    const uint32_t x = src == 3 || src == 14 ? capture : src == 8 ? p : src == 9 ? a : 0;
                    const uint32_t y = rhs == 0 ? p : rhs == 1 ? a : 0;
                    const uint32_t value = (x + (word & (1 << 24) ? y : ~y) + !(word & (1 << 25))) & mask;
                    if (!(word & 4)) { zero = value == 0; negative = value & 0x800000; }
                    if (!(word & 2)) armedA = armedB = false;
                    if (!(word & 0x100)) pendingA = false;
                    if (!(word & 0x40)) pendingB = false;
                    if (dst == 0) a = value;
                    if (dst == 7) p = value;
                    if (!(word & 128)) { assert(dst == 2); matchA = value; armedA = true; }
                    if (!(word & 32)) { assert(dst == 3); matchB = value; armedB = true; }
                    if (format == 6) return;
                }
                else assert(format == 4 || format == 5);
            }
            assert(false);
        }
    };
}

int main()
{
    static_assert(IdleSequence(RawSequence(2)) == RawSequence(2));
    static_assert(IdleSequence(RawSequence(3)) == RawSequence(4));
    static_assert(IdleSequence(RawSequence(3) + 1) == RawSequence(4));
    static_assert(IdleSequence(mask) == 0);
    // Exercise the actual HSR, rise and fall threads with no CPU updates
    // between up to nine pulses. Both the match times and Sequence wrap at 24 bits.
    for (unsigned count = 0; count <= MaxFollowing; ++count)
    {
        Channel channel{true, QueueWords(count)};
        auto *f = channel.frame;
        channel.Run(Low + 2);
        f[Expected] = f[Sequence] = mask - 3;
        f[Start] = mask - 250;
        f[End] = f[Start] + 100;
        f[Minimum] = 90;
        f[Maximum] = 120;
        f[Command] = QueueCommand(false, count);
        for (unsigned i = 0; i < count; ++i)
        {
            const auto slot = count - 1 - i;
            f[Start1 + 4 * slot] = (f[Start] + (i + 1) * 200) & mask;
            f[End1 + 4 * slot] = (f[End] + (i + 1) * 200) & mask;
        }
        channel.Run(7);
        for (unsigned i = 0; i <= count; ++i)
        {
            assert(channel.armedA && !channel.armedB && f[LiveCount] == count - i);
            assert(channel.matchA == ((f[Start] + 200 * i) & mask));
            channel.armedA = false;
            channel.pendingA = true;
            const auto previous = f[CompletedOn];
            channel.Run(16, (channel.matchA + 15) & mask);
            assert(f[CompletedOn] == previous);
            assert(channel.armedB && channel.matchB == ((f[On] + 90) & mask));
            f[Command] = QueueCommand(false, 0);
            channel.Run(7); // stale sequence must not discard the live queue
            assert(f[LiveCount] == count - i);
            if (i == 0)
            {
                // Adjust a live dwell at every queue depth, including zero.
                f[Expected] = f[Sequence];
                f[Command] = QueueCommand(true, count);
                f[End] = f[On] + 110;
                channel.Run(7);
                assert(channel.matchB == f[End] && !channel.armedA && f[LiveCount] == count);
            }
            channel.armedB = false;
            channel.pendingB = true;
            channel.Run(12, channel.matchB);
            assert(f[Sequence] == RawSequence(2 * i) && f[Off] == channel.matchB);
            assert(f[CompletedOn] == f[On]);
        }
        assert(!channel.armedA && !channel.armedB);
    }
    {
        Channel channel{true, QueueWords(1)};
        auto *f = channel.frame;
        channel.Run(High + 2);
        f[Start] = 100;
        f[End] = 200;
        f[Minimum] = 80;
        f[Maximum] = 120;
        f[Command] = QueueCommand(false, 1);
        f[Start1] = 300;
        f[End1] = 400;
        channel.Run(7);
        channel.armedA = false;
        channel.Run(16, 100);
        f[Expected] = RawSequence(1);
        f[Command] = QueueCommand(true, 1);
        f[Start1] = 325;
        f[End1] = 425;
        channel.Run(7);
        channel.armedB = false;
        channel.Run(12, 200);
        assert(channel.armedA && channel.matchA == 325);
        channel.armedA = false;
        channel.pendingA = true;
        f[Expected] = RawSequence(2);
        f[Command] = Cancel;
        channel.Run(7);
        channel.Run(16, 325);
        assert(channel.armedB && channel.matchB == 425);
        f[Command] = QueueCommand(true, 1);
        f[Expected] = RawSequence(3);
        f[End] = 425;
        channel.Run(7);
        assert(f[LiveCount] == 1);
        f[Command] = Cancel;
        f[Expected] = RawSequence(4);
        channel.Run(7);
        assert(!f[LiveCount] && channel.armedB && channel.matchB == 425);
        channel.armedB = false;
        channel.Run(12, 425);
        assert(!channel.armedA && !channel.armedB);
    }
    // An edge has the same timestamp regardless of IRQ latency, including
    // across a TCR1 wrap, a 32-bit timer wrap and a capture of exactly zero.
    for (uint32_t offset : {0u, 1u, 0xfff123u, 0xfffffedcu})
    {
        for (uint32_t edge : {0u, 0x123450u, 0x0ffffff0u, 0xfffffff0u})
        {
            const uint32_t capture = (edge / 16 + offset) & mask;
            for (uint32_t delay : {32u, 384u, 100000u, 0x0fffffffu})
                assert(MPC5xxx::ETPUTimeBase::Expand(capture, offset, edge + delay) == edge);
        }
    }

    for (auto start : {1000u, 0xfffff0u, 0xffff00u})
    {
        for (auto inactive : {Low, High})
        {
            Channel channel;
            auto *f = channel.frame;
            channel.Run(inactive + 2);
            f[Command] = Arm;
            f[Start] = start;
            f[End] = (start + 300) & mask;
            f[Minimum] = 300;
            f[Maximum] = 300;
            channel.Run(7);
            assert(channel.armedA && channel.matchA == start);
            f[Command] = Cancel;
            channel.Run(7);
            assert(!channel.armedA && !channel.armedB);
            f[Command] = Arm;
            channel.Run(7);
            channel.armedA = false;
            channel.pendingA = true;
            channel.Run(7);
            assert(!channel.armedA && channel.pendingA);
            const uint32_t actual = (start + 40) & mask;
            channel.Run(16, actual);
            assert(f[Sequence] == RawSequence(1) && f[On] == actual && !channel.pendingA);
            assert(channel.armedB && channel.matchB == ((actual + 300) & mask));
            channel.Run(7); // stale arm
            assert(!channel.armedA);
            f[Expected] = RawSequence(1);
            f[Command] = Adjust;
            f[Minimum] = 200;
            f[Maximum] = 400;
            for (auto target : {150u, 250u, 450u})
            {
                f[End] = (actual + target) & mask;
                channel.Run(7);
                const auto expected = target < 200 ? 200 : target > 400 ? 400 : target;
                assert(channel.matchB == ((actual + expected) & mask));
            }
            f[Command] = Extend;
            f[End] = (actual + 800) & mask;
            channel.Run(7);
            assert(channel.matchB == f[End]);
            channel.armedB = false;
            channel.pendingB = true;
            channel.Run(12, channel.matchB);
            assert(!channel.pendingB && f[Sequence] == RawSequence(2) && f[Off] == f[End]);
            channel.Run(7); // stale close
            assert(!channel.armedA && !channel.armedB);
        }
    }
}
