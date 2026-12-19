#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace demo {
using std::wstring;
inline wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    wstring t(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), t.data(), n);
    return t;
}

// TSV 与 tools/results.py 同步。每个序列固定来源、设备、批次、场景、尺寸、画质和对照。
struct Results {
    struct Run {
        wstring id, sha, position, before, after, count, driver, frames;
        double mean;
    };
    struct Point {
        wstring block;
        Run a, b;
        double delta() const { return a.mean - b.mean; }
    };
    struct Series {
        wstring source, scene, device, batch, size, group, baseline, variant, drift;
        std::vector<Point> points;
        auto key() const { return std::tie(source,scene,device,batch,size,group,baseline,variant,drift); }
    };
    std::vector<Series> sets;
    size_t selected = 0, point = 0;
    bool invalid = false;

    static std::string read(const std::string& file, const std::string& base="results/") {
        std::ifstream f(base+file,std::ios::binary);
        if (!f) throw std::runtime_error("missing "+file);
        return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
    }
    static std::string check(const std::string& file, const std::string& expected, const std::string& base="results/") {
        auto bytes = read(file,base);
        UCHAR digest[32]{};
        if (bytes.empty() || bytes.size() > ULONG_MAX ||
            BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<PUCHAR>(bytes.data()),
                       ULONG(bytes.size()),digest,sizeof(digest)) != 0) throw std::runtime_error("SHA256 failed");
        std::ostringstream out;
        for (auto byte : digest) out << std::hex << std::setfill('0') << std::setw(2) << int(byte);
        if (out.str() != expected) throw std::runtime_error("digest mismatch: "+file);
        return bytes;
    }
    void load() {
        sets.clear();
        invalid = false;
        try {
            if (!std::filesystem::exists("results")) return;
            std::istringstream table(check("pairs.tsv",read("pairs.sha256")));
            std::string line;
            if (!std::getline(table,line)) throw std::runtime_error("empty index");
            std::istringstream header(line);
            std::string version, sha;
            header >> version;
            if (version != "azure-results-1") throw std::runtime_error("unsupported index");
            for (auto file : {"sphere.png","A.png","C.png"}) {
                header >> sha;
                check(file,sha);
            }
            std::set<std::string> files;
            while (std::getline(table,line)) {
                std::istringstream row(line);
                std::vector<wstring> f;
                for (std::string field; std::getline(row,field,'\t');) f.push_back(wide(field));
                if (f.size() != 28) throw std::runtime_error("invalid row");
                auto run = [&](int k) {
                    if (f[k+1].size() != 64 || f[k+1].find_first_not_of(L"0123456789abcdef") != wstring::npos)
                        throw std::runtime_error("malformed hash");
                    std::string hash;
                    for (wchar_t c : f[k+1]) hash.push_back(static_cast<char>(c));
                    if (files.insert(hash).second) check("raw/"+hash+".json",hash);
                    double mean = std::stod(f[k+2]);
                    if (!std::isfinite(mean) || mean <= 0) throw std::runtime_error("invalid mean");
                    return Run{f[k],f[k+1],f[k+3],f[k+4],f[k+5],f[k+6],f[k+7],f[k+8],mean};
                };
                Series s{f[0],f[1],f[2],f[3],f[4],f[5],f[6],f[7],f[8],{}};
                auto it = std::find_if(sets.begin(),sets.end(),[&](const auto& x){return x.key()==s.key();});
                if (it == sets.end()) { sets.push_back(s); it = sets.end()-1; }
                it->points.push_back({f[9],run(10),run(19)});
            }
            if (sets.empty()) throw std::runtime_error("no pairs");
            selected %= sets.size();
            point %= sets[selected].points.size();
        } catch (const std::exception&) {
            invalid = true;
            sets.clear();
        }
    }
    void cycle(UINT k) {
        if (sets.empty()) return;
        auto& s = sets[selected];
        if (k == 'N') { point = (point+1)%s.points.size(); return; }
        for (size_t i = 1; i <= sets.size(); ++i) {
            size_t j = (selected+i)%sets.size();
            auto& t = sets[j];
            bool same = t.device == s.device && t.batch == s.batch && t.scene == s.scene;
            if ((k=='T' && !same) ||
                (k=='G' && same && (t.size != s.size || t.group != s.group)) ||
                (k=='P' && same && t.size == s.size && t.group == s.group)) {
                selected = j;
                point = 0;
                break;
            }
        }
    }
};

}
