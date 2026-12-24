#include "common/json.hpp"
#include "common/text.hpp"

#include <iostream>
#include <string>

using nexora::Json;

static int failed = 0;

static void check(const std::string &name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

static bool refused(const std::string &text)
{
    try { Json::read(text); } catch (const nexora::Error &) { return true; }
    return false;
}

int main()
{
    const Json disk = Json::read(R"( {"blockdevices": [ {"name":"sda", "size":500107862016, "rm":false, "hotplug":true, "label":null,
        "children":[{"name":"sda1","fstype":"ntfs","label":"Disque \u00e0 moi \"1\"","mountpoints":[null]}]}, {"name":"sr0"} ]} )");
    const Json &first = disk["blockdevices"].list.at(0), &part = first["children"].list.at(0);
    check("a list of disks", disk["blockdevices"].list.size() == 2 && first["name"].words() == "sda");
    check("a size bigger than 32 bits", first["size"].whole() == 500107862016LL && first["size"].words() == "500107862016");
    check("yes, no and nothing", first["hotplug"].yes() && !first["rm"].yes() && first["label"].kind == Json::Kind::none && first["label"].words().empty());
    check("letters with accents and quotes", part["label"].words() == "Disque \xC3\xA0 moi \"1\"");
    check("what is not there is empty", part["children"]["nothing"].words().empty() && part["uuid"].whole() == 0 && !part["uuid"].yes());
    check("a letter written in two halves", Json::read(R"("\ud83d\ude00")").text == "\xF0\x9F\x98\x80");
    check("half a letter does not break the rest", Json::read(R"("a\ud83db")").text == "a\xEF\xBF\xBD" "b");
    check("numbers", Json::read("-1.5e3").number == -1500 && Json::read("0.42").number == 0.42 && Json::read("7").whole() == 7);
    check("the escapes", Json::read(R"("\\\/\n\t\r\b\f")").text == "\\/\n\t\r\b\f");
    check("empty ones", Json::read("[]").list.empty() && Json::read("{}").object.empty() && Json::read("\"\"").text.empty());
    for (const char *bad : {"", "{", "[1,", "{\"a\"}", "{\"a\":}", "\"abc", "\"\\u12\"", "\"\\x\"", "tru", "1 2", "nul", "--1", "[1 2]", "{1:2}", "1e999"})
        check(std::string("refused: ") + bad, refused(bad));
    check("a tower of lists is refused, not a crash", refused(std::string(100000, '[')));
    return failed != 0;
}
