#include <gyldan/generations/generations.h>
int other();

int main() {
    gyldan::generations::HeapStore store;
    auto tx = store.begin();
    auto value = gyldan::generations::HeapStore::fixed_ref<int>::create(
        tx, [](int &object) { object = 42; });
    auto snapshot = store.publish(std::move(tx));
    return *value.ref.read(snapshot) == 42 && other() == 168 ? 0 : 1;
}
