#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <functional>

struct TestCase { std::string name; std::function<void()> fn; };
inline std::vector<TestCase>& tests() { static std::vector<TestCase> v; return v; }
inline void registerTest(const std::string& name, std::function<void()> fn) {
    tests().push_back({name, fn});
}
#define TEST(name) \
    static void test_##name(); \
    static struct _reg_##name { _reg_##name(){ registerTest(#name, test_##name); } } _reg_inst_##name; \
    static void test_##name()

#define ASSERT_TRUE(x) do { if(!(x)){ fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); std::exit(1);} } while(0)
#define ASSERT_EQ(a,b) do { if((a)!=(b)){ fprintf(stderr,"FAIL %s:%d: %s != %s\n",__FILE__,__LINE__,#a,#b); std::exit(1);} } while(0)
#define ASSERT_STR_EQ(a,b) do { std::string _sa(a), _sb(b); if(_sa!=_sb){ fprintf(stderr,"FAIL %s:%d: [%s] != [%s]\n",__FILE__,__LINE__,_sa.c_str(),_sb.c_str()); std::exit(1);} } while(0)

inline int runAll() {
    int n = 0;
    for (auto& t : tests()) { t.fn(); ++n; printf("ok: %s\n", t.name.c_str()); }
    printf("ALL %d TESTS PASSED\n", n);
    return 0;
}