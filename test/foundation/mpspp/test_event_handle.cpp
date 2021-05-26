#include <catch2/catch.hpp>

#include <splitio/foundation/mpspp/eventhandle.hpp>
#include <splitio/foundation/mpspp/event.hpp>

#include <memory>

TEST_CASE("MPSPP - EventHandle", "[MPSPP]")
{
    using splitio::foundation::mpspp::FileDescriptorEvent;
    using splitio::foundation::mpspp::EventHandle;

    bool executed{false};
    std::shared_ptr<FileDescriptorEvent> e1{std::make_shared<FileDescriptorEvent>(123, [&executed](bool read, bool write) {
        (void)read;
        (void)write;
        executed = true;
    })};

    EventHandle<FileDescriptorEvent> handle{e1};
    handle.exec_if_valid([](const std::shared_ptr<FileDescriptorEvent>& e) { e->invoke_handler(); });
    REQUIRE(executed);

    e1.reset();
    handle.exec_if_valid([](const std::shared_ptr<FileDescriptorEvent>& e) { (void)e; REQUIRE(false); });
}
