// Test for skip_default_members option
// Related to GitHub issue #855

#include <algorithm>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "glaze/glaze.hpp"
#include "ut/ut.hpp"

using namespace ut;

struct DefaultObj
{
   std::string name{};
   int age{};
   double score{};
   bool active{};
   std::vector<int> tags{};
   std::map<std::string, int> metadata{};
};

struct skip_defaults_opts : glz::opts
{
   bool skip_default_members = true;
};

struct ConnectionOptions
{
   bool enabled = true;
   unsigned port = 443;
   std::string transport = "tcp";
   std::vector<int> ports{443};
   std::vector<int> tags;
   bool operator==(const ConnectionOptions&) const = default;
};

struct NamedOptions
{
   bool active = true;
   int count = 5;
};

template <>
struct glz::meta<NamedOptions>
{
   using T = NamedOptions;
   static constexpr auto value = object("on", &T::active, "limit", &T::count);
};

suite skip_default_members_tests = [] {
   "declared defaults retain explicit false zero and empty values"_test = [] {
      constexpr auto opts = glz::opts_omit_defaults<ConnectionOptions>{};
      std::vector<ConnectionOptions> items{{}, {false, 0, "", {}, {7}}};
      const auto encoded = glz::write<opts>(items);
      expect(encoded &&
             *encoded == R"([{"ports":[443]},{"enabled":false,"port":0,"transport":"","ports":[],"tags":[7]}])");
      std::vector<ConnectionOptions> copy;
      expect(encoded && !glz::read_json(copy, *encoded));
      expect(copy == items);
      const auto ordinary = glz::write_json(items);
      expect(ordinary && ordinary->find(R"("enabled":true)") != std::string::npos);
   };

   "declared defaults support member pointers and leave unrelated types alone"_test = [] {
      struct Envelope
      {
         int version = 2;
         NamedOptions config;
      };
      constexpr auto options = glz::opts_omit_defaults<NamedOptions>{};
      const auto defaults = glz::write<options>(Envelope{});
      expect(defaults && *defaults == R"({"version":2,"config":{}})");
      const auto changed = glz::write<options>(Envelope{2, {false, 5}});
      expect(changed && *changed == R"({"version":2,"config":{"on":false}})");
   };

   "one writer can emit full and compact documents"_test = [] {
      struct Row
      {
         std::string left, right, a_key_longer_than_the_initial_output_buffer_padding_for_this_object;
         NamedOptions named;
         std::optional<unsigned> port;
      };
      constexpr auto opts = glz::opts_omit_defaults<Row, NamedOptions>{};
      const std::vector<Row> rows{{}, {"x", "y", std::string(2048, 'z'), {false, 5}, 0}};
      glz::json_defaults_context ctx{};
      std::string buffer(1, ' ');
      expect(!glz::write<opts>(rows, buffer, ctx));
      const auto compact = buffer;
      expect(compact.starts_with(R"([{},{"left":"x","right":"y")"));
      expect(compact.ends_with(R"("named":{"on":false},"port":0}])"));
      ctx.omit_defaults = false;
      expect(!glz::write<opts>(rows, buffer, ctx));
      const auto full = glz::write_json(rows);
      expect(full && buffer == *full);
      ctx.omit_defaults = true;
      expect(!glz::write<opts>(rows, buffer, ctx));
      expect(buffer == compact);
   };

   "compact pretty writes respect bounded output"_test = [] {
      constexpr auto opts = glz::opts_omit_defaults<ConnectionOptions>{glz::opts{.prettify = true}};
      const ConnectionOptions item{false, 0, "", {}, {1, 2}};
      const auto expected = glz::write<glz::opts{.prettify = true}>(item);
      expect(bool(expected));
      for (size_t size = 0; size <= 512; ++size) {
         std::vector<char> bytes(size + 32, '@');
         std::span<char> buffer(bytes.data(), size);
         const auto result = glz::write<opts>(item, buffer);
         expect(result.count <= size);
         expect(std::all_of(bytes.begin() + size, bytes.end(), [](char c) { return c == '@'; }));
         if (result) {
            expect(size != 512 && result.ec == glz::error_code::buffer_overflow);
         }
         else {
            expect(std::string_view(bytes.data(), result.count) == *expected);
         }
      }
   };

   "nested defaults require opt in for each record"_test = [] {
      struct TLS
      {
         bool enabled = true;
         std::string host = "local";
         std::vector<std::string> protocols;
         bool operator==(const TLS&) const = delete;
      };
      struct Endpoint
      {
         TLS tls;
         NamedOptions settings;
      };
      struct Document
      {
         int id = 1;
         Endpoint endpoint;
         std::string name = "test";
      };
      constexpr auto opts = glz::opts_omit_defaults<Document, Endpoint, TLS, NamedOptions>{};
      auto encoded = glz::write<opts>(Document{});
      expect(encoded && *encoded == "{}");
      Document value{2, {{false, "", {}}, {true, 0}}, "changed"};
      encoded = glz::write<opts>(value);
      expect(encoded && *encoded == R"({"id":2,"endpoint":{"tls":{"enabled":false,"host":""},"settings":{"limit":0}},"name":"changed"})");
      Document restored{};
      expect(encoded && !glz::read_json(restored, *encoded));
      expect(!restored.endpoint.tls.enabled && restored.endpoint.tls.host.empty() && restored.endpoint.settings.count == 0);
      constexpr auto partial = glz::opts_omit_defaults<Endpoint, TLS>{};
      auto kept = glz::write<partial>(Endpoint{});
      expect(kept && *kept == R"({"settings":{"on":true,"limit":5}})");
      constexpr auto nested = glz::opts_omit_defaults<Endpoint, TLS, NamedOptions>{};
      auto array = glz::write<nested>(std::vector<Endpoint>{{}, {}});
      expect(array && *array == "[{},{}]");
   };

   "nested empty optionals respect the null policy"_test = [] {
      struct Extra
      {
         std::optional<int> direction;
      };
      struct Item
      {
         Extra extra;
      };
      constexpr auto compact = glz::opts_omit_defaults<Item, Extra>{};
      auto defaults = glz::write<compact>(Item{});
      expect(defaults && *defaults == "{}");
      auto zero = glz::write<compact>(Item{{0}});
      expect(zero && *zero == R"({"extra":{"direction":0}})");
      constexpr auto explicit_null = glz::opts_omit_defaults<Item, Extra>{glz::opts{.skip_null_members = false}};
      auto present = glz::write<explicit_null>(Item{});
      expect(present && *present == R"({"extra":{"direction":null}})");
   };

   "nested nonempty containers retain the original value or explicit clear"_test = [] {
      struct Group
      {
         ConnectionOptions connection;
      };
      constexpr auto opts = glz::opts_omit_defaults<Group, ConnectionOptions>{};
      auto value = glz::write<opts>(Group{});
      expect(value && *value == R"({"connection":{"ports":[443]}})");
      Group empty{};
      empty.connection.ports.clear();
      value = glz::write<opts>(empty);
      expect(value && *value == R"({"connection":{"ports":[]}})");
   };

   "omit defaults preserves null policy and JSON separators"_test = [] {
      struct Config
      {
         int port = 443;
         std::optional<int> timeout = 30;
         bool active = true;
      };
      constexpr auto options = glz::opts_omit_defaults<Config>{glz::opts{.skip_null_members = false, .prettify = true}};
      Config value{443, std::nullopt, false};
      const auto data = glz::write<options>(value);
      expect(data && data->find("port") == std::string::npos);
      Config result{};
      expect(data && !glz::read_json(result, *data));
      expect(!result.timeout && !result.active && result.port == 443);
   };

   "all_defaults_skipped"_test = [] {
      DefaultObj obj{};

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({})") << buffer;
   };

   "non_default_string_included"_test = [] {
      DefaultObj obj{};
      obj.name = "Alice";

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"name":"Alice"})") << buffer;
   };

   "non_default_int_included"_test = [] {
      DefaultObj obj{};
      obj.age = 30;

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"age":30})") << buffer;
   };

   "non_default_double_included"_test = [] {
      DefaultObj obj{};
      obj.score = 9.5;

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"score":9.5})") << buffer;
   };

   "non_default_bool_included"_test = [] {
      DefaultObj obj{};
      obj.active = true;

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"active":true})") << buffer;
   };

   "non_default_vector_included"_test = [] {
      DefaultObj obj{};
      obj.tags = {1, 2, 3};

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"tags":[1,2,3]})") << buffer;
   };

   "non_default_map_included"_test = [] {
      DefaultObj obj{};
      obj.metadata = {{"key", 42}};

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"metadata":{"key":42}})") << buffer;
   };

   "mixed_defaults_and_non_defaults"_test = [] {
      DefaultObj obj{};
      obj.name = "Bob";
      obj.active = true;
      obj.tags = {10};

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);
      expect(buffer == R"({"name":"Bob","active":true,"tags":[10]})") << buffer;
   };

   "without_skip_default_all_written"_test = [] {
      DefaultObj obj{};

      std::string buffer{};
      auto ec = glz::write_json(obj, buffer);
      expect(!ec);
      // Without skip_default_members, all fields are written
      expect(buffer == R"({"name":"","age":0,"score":0,"active":false,"tags":[],"metadata":{}})") << buffer;
   };

   "roundtrip_with_defaults"_test = [] {
      DefaultObj obj{};
      obj.name = "Charlie";
      obj.age = 25;

      std::string buffer{};
      auto ec = glz::write<skip_defaults_opts{}>(obj, buffer);
      expect(!ec);

      DefaultObj obj2{};
      auto ec2 = glz::read_json(obj2, buffer);
      expect(!ec2);
      expect(obj2.name == "Charlie");
      expect(obj2.age == 25);
      // Defaults remain as defaults since they were not in JSON
      expect(obj2.score == 0.0);
      expect(obj2.active == false);
      expect(obj2.tags.empty());
      expect(obj2.metadata.empty());
   };
};

int main() { return 0; }
