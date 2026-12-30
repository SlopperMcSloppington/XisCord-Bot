// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace xc {
// The source is borrowed only during selection. Consumers share a sealed,
// anonymous copy and each supplies its own offset.
class FileSnapshot final {
    int fd=-1;
    std::int64_t length=0;
public:
    static constexpr std::int64_t limit=10*1024*1024;
    enum class Result { Ok, Invalid, TooLarge, Full };
    FileSnapshot()=default;
    ~FileSnapshot();
    FileSnapshot(const FileSnapshot &)=delete;
    FileSnapshot &operator=(const FileSnapshot &)=delete;
    // Feed the digest from the same chunks written to the snapshot.
    // Only commit the digest after capture returns Ok.
    using Update=std::function<bool(const char *,std::size_t)>;
    Result capture(const std::string &path,std::int64_t remaining=limit,int clipboard=-1,
                   const Update &update={});
    bool sealed() const;
    std::int64_t size() const {return length;}
    std::int64_t read(char *out,std::int64_t count,std::int64_t offset) const;
};
}
