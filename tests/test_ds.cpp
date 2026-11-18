#include <cassert>
#include <iostream>
#include <string>

#include "../src/ds/dynamic_array.hpp"
#include "../src/ds/linked_queue.hpp"
#include "../src/ds/hash_table.hpp"

void testDynamicArray() {
    ds::DynamicArray<int> arr;
    assert(arr.empty());
    for (int i = 0; i < 1000; ++i) {
        arr.push_back(i * 2);
    }
    assert(arr.size() == 1000);
    assert(arr[0] == 0);
    assert(arr[999] == 1998);
    assert(arr.back() == 1998);

    ds::DynamicArray<int> copyArr = arr;
    assert(copyArr.size() == 1000);
    assert(copyArr[500] == 1000);

    ds::DynamicArray<int> moveArr = std::move(copyArr);
    assert(moveArr.size() == 1000);
    assert(copyArr.empty());
    std::cout << "[PASS] DynamicArray\n";
}

void testLinkedQueue() {
    ds::LinkedQueue<std::string> q;
    assert(q.empty());
    q.push("alpha");
    q.push("beta");
    q.push("gamma");
    assert(q.size() == 3);

    std::string out;
    assert(q.pop(out) && out == "alpha");
    assert(q.pop(out) && out == "beta");
    q.push("delta");
    assert(q.pop(out) && out == "gamma");
    assert(q.pop(out) && out == "delta");
    assert(!q.pop(out));
    assert(q.empty());
    std::cout << "[PASS] LinkedQueue\n";
}

void testHashTable() {
    ds::HashTable<std::string, int> ht;
    assert(ht.empty());

    // Trigger multiple prime rehashes
    for (int i = 0; i < 5000; ++i) {
        ht.insert("term_" + std::to_string(i), i);
    }
    assert(ht.size() == 5000);

    for (int i = 0; i < 5000; ++i) {
        int* val = ht.find("term_" + std::to_string(i));
        assert(val != nullptr && *val == i);
    }
    assert(ht.find("nonexistent") == nullptr);

    // Test in-place update via get_or_insert
    ht.get_or_insert("term_42") += 100;
    assert(*ht.find("term_42") == 142);

    // Test erase
    assert(ht.erase("term_42"));
    assert(ht.find("term_42") == nullptr);
    assert(ht.size() == 4999);

    // Test copy & move
    ds::HashTable<std::string, int> htCopy = ht;
    assert(htCopy.size() == 4999);
    assert(*htCopy.find("term_100") == 100);

    ds::HashTable<std::string, int> htMove = std::move(htCopy);
    assert(htMove.size() == 4999);
    assert(htCopy.empty());

    // Integer key test
    ds::HashTable<uint32_t, double> docScores;
    for (uint32_t id = 1; id <= 2000; ++id) {
        docScores.get_or_insert(id) += 1.5 * id;
    }
    assert(docScores.size() == 2000);
    assert(*docScores.find(100) == 150.0);

    std::cout << "[PASS] HashTable\n";
}

int main() {
    testDynamicArray();
    testLinkedQueue();
    testHashTable();
    std::cout << "All custom data structure tests passed!\n";
    return 0;
}
