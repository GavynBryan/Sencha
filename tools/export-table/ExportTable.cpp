#include "CoffExports.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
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

    void WriteModuleDefinition(std::ostream& out, const std::set<std::string>& names)
    {
        out << "EXPORTS\n";
        for (const std::string& name : names)
            out << '\t' << name << '\n';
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

    std::ofstream definition(argv[2]);
    WriteModuleDefinition(definition, names);
    definition.close();
    if (!definition)
    {
        std::cerr << "sencha-export-table: cannot write " << argv[2] << '\n';
        return 1;
    }
    std::cout << "sencha-export-table: " << names.size() << " functions exported\n";
    return 0;
}
