#include <app/GameServices.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
std::vector<std::string> Ended;

struct Store
{
    ~Store() { Ended.push_back("Store destroyed"); }
    void Close() { Ended.push_back("Store closed"); }
};

struct Reader
{
    explicit Reader(Store& store)
        : Source(store)
    {
    }
    ~Reader() { Ended.push_back("Reader destroyed"); }
    void Close() { Ended.push_back("Reader closed"); }
    Store& Source;
};

struct Plain
{
};
} // namespace

TEST(GameServices, ServicesCloseAndDieLastAddedFirst)
{
    Ended.clear();
    LoggingProvider logging;
    World world;
    {
        GameServices services(world, nullptr, nullptr, logging.GetLogger<GameServices>());
        Store& store = services.Add<Store>();
        Reader& reader = services.Add<Reader>(store);
        services.Add<Plain>();
        EXPECT_EQ(&reader.Source, services.Get<Store>());

        services.Close();
        services.Close();
        EXPECT_EQ(Ended, (std::vector<std::string>{ "Reader closed", "Store closed" }));
        EXPECT_EQ(services.Get<Reader>(), &reader) << "a closed service stays until the systems are gone";
    }
    EXPECT_EQ(Ended, (std::vector<std::string>{ "Reader closed", "Store closed", "Reader destroyed",
                                                "Store destroyed" }));
}

TEST(GameServices, AServiceNobodyAddedIsNull)
{
    LoggingProvider logging;
    World world;
    const GameServices services(world, nullptr, nullptr, logging.GetLogger<GameServices>());
    EXPECT_EQ(services.Get<Store>(), nullptr);
}
