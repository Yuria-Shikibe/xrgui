module;
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif
export module mo_yanxi.platform.file_publish;
import std;

export namespace mo_yanxi::platform {
// Replace an existing destination without deleting it before the rename.
[[nodiscard]] inline std::error_code publish_file(const std::filesystem::path& temporary,
                                                const std::filesystem::path& destination) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return {};
    return {static_cast<int>(GetLastError()), std::system_category()};
#else
    std::error_code error;
    std::filesystem::rename(temporary, destination, error);
    return error;
#endif
}
}
