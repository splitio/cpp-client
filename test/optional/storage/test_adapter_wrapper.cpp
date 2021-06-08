#include <catch2/catch.hpp>

#include <splitio/optional/storage/wrapper.hpp>

#include <map>

// containers
#include <vector>
#include <list>

using splitio::optional::storage::UserAdapterWrapper;

struct NonPipelineAdapter
{
    static constexpr const bool HasPipelineSupport = false;

    std::string get(const std::string&) { calls["get"]++; return ""; }
    std::string get_keys_by_prefix(const std::string&) { calls["get_keys_by_prefix"]++; return ""; }
    std::string get_many(const std::string&) { calls["get_many"]++; return ""; }
    void set_many(const std::string&) { calls["set_many"]++; }
    void del_many(const std::string&) { calls["del_many"]++; }
    void incrby(const std::string&, int64_t) { calls["incrby"]++; }
  
    std::map<std::string, int64_t> calls;
};

TEST_CASE("user storage adapter wrapper w/o pipeline tests", "[pluggable-storages]")
{
    NonPipelineAdapter adapter;
    using UWA = UserAdapterWrapper<NonPipelineAdapter>;
    UWA wrapper{adapter};
    wrapper.execute_in_pipeline([](UWA::pipeline_t& pipeline) {
        pipeline.get("some");
        pipeline.get_keys_by_prefix("some");
        pipeline.get_keys_by_prefix("some");
        pipeline.get_many("some");
        pipeline.get_many("some");
        pipeline.get_many("some");
        pipeline.set_many("some");
        pipeline.set_many("some");
        pipeline.set_many("some");
        pipeline.set_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
    });

    REQUIRE(wrapper.adapter().calls["get"] == 1);
    REQUIRE(wrapper.adapter().calls["get_keys_by_prefix"] == 2);
    REQUIRE(wrapper.adapter().calls["get_many"] == 3);
    REQUIRE(wrapper.adapter().calls["set_many"] == 4);
    REQUIRE(wrapper.adapter().calls["del_many"] == 5);
    REQUIRE(wrapper.adapter().calls["incrby"] == 6);
};

struct WithPipelineAdapter
{
    struct Pipeline;
    static constexpr const bool HasPipelineSupport = true;
    using pipeline_t = Pipeline;

    struct Pipeline
    {
        Pipeline() = default;
        std::string get(const std::string&) { calls["get"]++; return ""; }
        std::string get_keys_by_prefix(const std::string&) { calls["get_keys_by_prefix"]++; return ""; }
        std::string get_many(const std::string&) { calls["get_many"]++; return ""; }
        void set_many(const std::string&) { calls["set_many"]++; }
        void del_many(const std::string&) { calls["del_many"]++; }
        void incrby(const std::string&, int64_t) { calls["incrby"]++; }
        std::map<std::string, int64_t> calls;
    };

    // return a reference to a per-adapter pipeline isntance so we can inspect it
    static Pipeline pipeline() { return Pipeline{}; } 
    void execute_pipeline(const Pipeline& p) { calls["execute_pipeline"]++; pipe = p; }

    std::string get(const std::string&) { calls["get"]++; return ""; }
    std::string get_keys_by_prefix(const std::string&) { calls["get_keys_by_prefix"]++; return ""; }
    std::string get_many(const std::string&) { calls["get_many"]++; return ""; }
    void set_many(const std::string&) { calls["set_many"]++; }
    void del_many(const std::string&) { calls["del_many"]++; }
    void incrby(const std::string&, int64_t) { calls["incrby"]++; }
    std::map<std::string, int64_t> calls;
  
    Pipeline pipe;
};



TEST_CASE("user storage adapter wrapper w/pipeline tests", "[pluggable-storages]")
{
    using UWA = UserAdapterWrapper<WithPipelineAdapter>;
    UWA wrapper{WithPipelineAdapter{}};
    wrapper.execute_in_pipeline([](UWA::pipeline_t& pipeline) {
        pipeline.get("some");
        pipeline.get_keys_by_prefix("some");
        pipeline.get_keys_by_prefix("some");
        pipeline.get_many("some");
        pipeline.get_many("some");
        pipeline.get_many("some");
        pipeline.set_many("some");
        pipeline.set_many("some");
        pipeline.set_many("some");
        pipeline.set_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.del_many("some");
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
        pipeline.incrby("some", 1);
    });

    REQUIRE(wrapper.adapter().calls["execute_pipeline"] == 1);
    REQUIRE(wrapper.adapter().pipe.calls["get"] == 1);
    REQUIRE(wrapper.adapter().pipe.calls["get_keys_by_prefix"] == 2);
    REQUIRE(wrapper.adapter().pipe.calls["get_many"] == 3);
    REQUIRE(wrapper.adapter().pipe.calls["set_many"] == 4);
    REQUIRE(wrapper.adapter().pipe.calls["del_many"] == 5);
    REQUIRE(wrapper.adapter().pipe.calls["incrby"] == 6);
};

