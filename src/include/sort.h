#ifndef CCDB_SORT_H
#define CCDB_SORT_H
#include <memory>
#include <string>

namespace url_sort {
    class CityDatabase;
#ifdef CCDB_WITH_GEOIP_AWARE_IP_SORTING
    // An empty path selects the embedded database. A failed open returns null.
    std::shared_ptr<const CityDatabase> load_city_database(const std::string& path);
    std::string geoip_label(const CityDatabase& database, const std::string& host,
                            const std::string& destination);
#endif
    bool sort_url_if_fit(const std::string& a, const std::string& b,
                         const CityDatabase* database = nullptr);
}

#endif //CCDB_SORT_H
