#include "model/Project.h"
#include <tracktion_graph/tracktion_graph.h>
#include <catch2/catch_test_macros.hpp>
#include <mutex>
#include <set>
#include <thread>

namespace
{
namespace graph = tracktion::graph;

struct Seen
{
    std::mutex mutex;
    std::set<std::thread::id> urgent, others;
};

/** Takes a while, so that every thread gets one of these, and notes whether its thread is a realtime one. */
struct Work final : graph::Node
{
    explicit Work (Seen& s) : seen (s) {}

    graph::NodeProperties getNodeProperties() override
    {
        graph::NodeProperties p;
        p.hasAudio = true;
        p.numberOfChannels = 1;
        return p;
    }

    bool isReadyToProcess() override    { return true; }

    void process (ProcessContext&) override
    {
        const auto end = juce::Time::getMillisecondCounterHiRes() + 0.5;
        while (juce::Time::getMillisecondCounterHiRes() < end) {}
        const std::scoped_lock lock (seen.mutex);
        (graph::isCurrentThreadRealtime() ? seen.urgent : seen.others).insert (std::this_thread::get_id());
    }

    Seen& seen;
};
}

TEST_CASE ("the threads that work on a block are as urgent as macOS allows, and the one that makes them isn't", "[engine][threads]")
{
    Seen seen;
    graph::LockFreeMultiThreadedNodePlayer player (graph::getPoolCreatorFunction (graph::ThreadPoolStrategy::lightweightSemHybrid));
    player.setNumThreads (2);

    std::vector<std::unique_ptr<graph::Node>> work;
    for (int i = 0; i < 12; ++i) work.push_back (std::make_unique<Work> (seen));
    player.setNode (std::make_unique<graph::SummingNode> (std::move (work)), 48000.0, 512);

    choc::buffer::ChannelArrayBuffer<float> audio (1, 512);
    tracktion::engine::MidiMessageArray midi;

    for (int i = 0; i < 100; ++i)
    {
        audio.clear();
        midi.clear();
        const auto range = juce::Range<std::int64_t>::withStartAndLength (i * 512, 512);
        player.process ({ 512, range, { audio.getView(), midi } });
    }

    player.clearNode();
    CHECK_FALSE (graph::isCurrentThreadRealtime());
    CHECK (seen.urgent.count (std::this_thread::get_id()) == 0);

   #if JUCE_MAC
    CHECK (seen.urgent.size() >= 1);
    seen.others.erase (std::this_thread::get_id());
    CHECK (seen.others.empty());
   #endif

    CHECK (graph::getNumCoresForRealtime() >= 1);
    CHECK (graph::getNumCoresForRealtime() <= juce::SystemStats::getNumCpus());
}
