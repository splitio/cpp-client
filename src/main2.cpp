#include <iostream>
#include <iterator>
#include <utility>
#include <vector>
#include <algorithm>
#include <sstream>
#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/serialization/json.hpp>

using splitio::foundation::coreutil::if_all;

class InList
{
    public:
    template<class Serializer>
    typename Serializer::document_t to_document() const
    {
        auto doc{Serializer::make_document()};
        doc.add_string("prop", prop_);
        return doc;
    }

    template<class Serializer>
    static InList from_document(const typename Serializer::document_t& document)
    {
        auto prop_n{document.get_string("prop")};
        return InList{prop_n.has_result() ? prop_n.result() : ""};
    }

    explicit InList(std::string prop) : 
        prop_{std::move(prop)}
    {}

    const std::string& prop() const { return prop_; }

    private:
    std::string prop_;
};

class Nested
{
    public:
    template<class Serializer>
    typename Serializer::document_t to_document()
    {
        auto doc{Serializer::make_document()};
        doc.add_int("prop_n", prop_n_);
        return doc;
    }

    template<class Serializer>
    static Nested from_document(const typename Serializer::document_t& document)
    {
        auto prop{document.get_int("prop_n")};
        return Nested{prop.has_result() ? prop.result() : 0};
    }

    explicit Nested(int64_t prop_n)
        : prop_n_{prop_n}
    {}

    int64_t prop_n() const { return prop_n_; }

    private:
    int64_t prop_n_;
};

class Nester
{
    public:
    template<class Serializer>
    typename Serializer::document_t to_document()
    {
        auto doc{Serializer::make_document()};
        doc.add_document("n1", n1_.to_document<Serializer>());
        doc.add_document("n2", n2_.to_document<Serializer>());
        for (const auto& listed: listed_) {
            doc.add_to_array("listed", listed.to_document<Serializer>());
        }
        return doc;
    }

    template<class Serializer>
    static Nester from_document(const typename Serializer::document_t& document)
    {
        Nester n;
        using Document = typename Serializer::document_t;
        using ArrayIterator = typename Document::ArrayIterator;
        using View = typename ArrayIterator::View;
        document.get_document("n1").on_success([&n](Document&& d) { n.n1_ = Nested::from_document<Serializer>(d); });
        document.get_document("n2").on_success([&n](Document&& d) { n.n2_ = Nested::from_document<Serializer>(d); });
        if_all([&n](ArrayIterator begin, ArrayIterator end) {
            std::for_each(begin, end, [&n](View& item) {
                item.as_document().on_success([&n](Document&& d) { n.listed_.push_back(InList::from_document<Serializer>(d)); });
            });
        }, document.begin("listed"), document.end("listed"));
        return n;
    }

    Nester(Nested n1, Nested n2) : 
        n1_{n1}, n2_{n2}
    {}

    void addInList(InList i)
    {
        listed_.push_back(std::move(i));
    }

    std::string all() {
        std::stringstream ret;
        ret <<  "N1: " << n1_.prop_n() << ",N2:" << n2_.prop_n() << "l: " << listed_[0].prop() << ',' << listed_[1].prop() << '\n';
        return ret.str();
    }

    private:
    Nester() : 
        n1_{0},
        n2_{0}
    {}

    Nested n1_;
    Nested n2_;
    std::vector<InList> listed_;
};


int main(int argc, char* argv[])
{
    (void)argc;
    (void)argv;

    using splitio::foundation::serialization::json::Serializer;
    using splitio::foundation::serialization::json::Document;

    InList pindonga{"hola que tal"};
    std::cout << Serializer::serialize(pindonga).result() << '\n';

    std::string json_in_list{R"({"prop": "hello world"})"};
    std::cout << Serializer::deserialize<InList>(json_in_list).result().prop() << '\n';

    Nested n{567};
    std::cout << Serializer::serialize(n).result() << '\n';

    Nester nn{Nested{1}, Nested{2}};
    nn.addInList(InList{"pepe"});
    nn.addInList(InList{"carlos"});
    std::cout << Serializer::serialize(nn).result() << '\n';

    std::string json_nester{R"({"listed":[{"prop":"caca1"},{"prop":"caca2"}],"n1":{"prop_n":5},"n2":{"prop_n":8}})"};
    std::cout << Serializer::deserialize<Nester>(json_nester).result().all();
    return 0;
}
