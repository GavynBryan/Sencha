#include "CoffExports.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    std::vector<std::byte> ReadObject(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
            throw CoffError("cannot open");
        std::vector<std::byte> bytes(static_cast<std::size_t>(file.tellg()));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()),
                       static_cast<std::streamsize>(bytes.size())))
            throw CoffError("cannot read");
        return bytes;
    }

    std::string ModuleDefinition(const std::set<std::string>& names)
    {
        std::string text = "EXPORTS\n";
        for (const std::string& name : names)
            text += '\t' + name + '\n';
        return text;
    }

    // Rewriting an unchanged table would make the next build link again.
    bool WriteIfChanged(const char* path, const std::string& text)
    {
        if (std::ifstream current(path); current)
        {
            std::ostringstream existing;
            existing << current.rdbuf();
            if (existing.str() == text)
                return true;
        }
        std::ofstream out(path);
        out << text;
        out.close();
        return static_cast<bool>(out);
    }
}

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        std::cerr << "usage: sencha-export-table <object list> <output .def>\n";
        return 2;
    }

    std::ifstream objects(argv[1]);
    if (!objects)
    {
        std::cerr << "sencha-export-table: cannot open " << argv[1] << '\n';
        return 1;
    }

    std::set<std::string> names;
    for (std::string path; std::getline(objects, path);)
    {
        if (path.empty())
            continue;
        try
        {
            CollectExportedFunctions(ReadObject(path), names);
        }
        catch (const std::exception& error)
        {
            std::cerr << "sencha-export-table: " << path << ": " << error.what() << '\n';
            return 1;
        }
    }

    if (names.empty())
    {
        std::cerr << "sencha-export-table: no functions to export in " << argv[1] << '\n';
        return 1;
    }
    if (!WriteIfChanged(argv[2], ModuleDefinition(names)))
    {
        std::cerr << "sencha-export-table: cannot write " << argv[2] << '\n';
        return 1;
    }
    std::cout << "sencha-export-table: " << names.size() << " functions exported\n";
    return 0;
}
