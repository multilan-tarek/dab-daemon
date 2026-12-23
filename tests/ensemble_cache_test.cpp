#include "../src/helper/ensemble_cache.h"

#include <filesystem>
#include <stdexcept>
#include <unistd.h>

namespace {
void require(const bool condition) {
    if (!condition) {
        throw std::runtime_error("Ensemble database persistence check failed");
    }
}
}

int main() {
    const auto root = std::filesystem::temp_directory_path() / ("dab-ensemble-cache-" + std::to_string(getpid()));
    const auto database = root / "persistent";
    const auto logos = root / "volatile/logos";
    std::filesystem::create_directories(logos);
    FICDecoder::Service service{};
    service.id = 0xD210;
    service.ecc = 0xE0;
    service.label = "Deutschlandfunk";
    service.short_label = "Dlf";
    service.subchannel.id = 1;
    service.subchannel.bitrate = 128;
    const EnsembleCache::Ensemble ensemble{
        .channel = "5A",
        .frequency = 174928,
        .ensemble_id = 0xC181,
        .ecc = 0xE0,
        .label = "Test Ensemble",
        .short_label = "Test Ens",
        .services = {service}};
    {
        EnsembleCache cache(0, database.string());
        require(cache.update(ensemble, true));
        require(std::filesystem::is_regular_file(database / "ensembles.cache"));
    }
    std::filesystem::remove_all(root / "volatile");
    {
        EnsembleCache restored(0, database.string());
        require(restored.get_ensembles() == std::vector<EnsembleCache::Ensemble>{ensemble});
        auto incomplete = ensemble;
        incomplete.services.clear();
        require(!restored.update(incomplete, false));
    }
    {
        EnsembleCache restarted(1, database.string());
        require(restarted.get_ensembles() == std::vector<EnsembleCache::Ensemble>{ensemble});
    }
    std::filesystem::remove_all(root);
    return 0;
}
