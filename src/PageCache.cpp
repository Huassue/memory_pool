#include "PageCache.h"
#include <sys/mman.h> //Linux/Unix 系统下使用的一个头文件
#include <cstring>

namespace zyx_memoryPool
{
    /*
    为什么 PageCache 用互斥锁，而不和 ThreadCache 一样用自旋锁？
        PageCache 的访问频率相对较低（只有 ThreadCache 不够用时才访问）。
        这里操作的时间比较长（涉及 std::map 操作、甚至 mmap 系统调用）。
        用自旋锁会浪费 CPU，互斥锁更合适。
        所以，ThreadCache 里用的是 轻量级自旋锁，
        而 PageCache 里用的是 std::mutex（阻塞锁）。   
    */

void* PageCache::allocateSpan(size_t numPages)
{
    std::lock_guard<std::mutex> lock(mutex_);

    // 查找合适的空闲span
    // lower_bound函数返回第一个大于等于numPages的元素的迭代器
    auto it = freeSpans_.lower_bound(numPages);
    if (it != freeSpans_.end())
    {
        Span* span = it->second;  //second是span链表

        // 将取出的span从原有的空闲链表freeSpans_[it->first]中移除
        if (span->next)
        {
            freeSpans_[it->first] = span->next; // 同一个 key 下挂的是同大小的 span 链表，span->next 一定和 freeSpans_[it->first] 对应的页数相同
        }
        else
        {
            freeSpans_.erase(it);
        }

        // 如果span大于需要的numPages则进行分割
        if (span->numPages > numPages) 
        {
            Span* newSpan = new Span;
            newSpan->pageAddr = static_cast<char*>(span->pageAddr) + 
                                numPages * PAGE_SIZE;
            newSpan->numPages = span->numPages - numPages;
            newSpan->next = nullptr;

            // 将超出部分放回空闲Span*列表头部
            auto& list = freeSpans_[newSpan->numPages];
            newSpan->next = list;
            list = newSpan;
            
            span->numPages = numPages;
        }

        // 记录span信息用于回收
        spanMap_[span->pageAddr] = span;
        return span->pageAddr;
    }

    // 没有合适的span，向系统申请
    void* memory = systemAlloc(numPages);
    if (!memory) return nullptr;

    // 创建新的span
    Span* span = new Span;
    span->pageAddr = memory;
    span->numPages = numPages;
    span->next = nullptr;

    // 记录span信息用于回收
    spanMap_[memory] = span;
    return memory;
}

void PageCache::deallocateSpan(void* ptr, size_t numPages)
{
    std::lock_guard<std::mutex> lock(mutex_);

    // 查找对应的span，没找到代表不是PageCache分配的内存，直接返回
    auto it = spanMap_.find(ptr);
    if (it == spanMap_.end()) return;

    Span* span = it->second;

    // 尝试合并相邻的span
    void* nextAddr = static_cast<char*>(ptr) + numPages * PAGE_SIZE;
    auto nextIt = spanMap_.find(nextAddr);
    
    if (nextIt != spanMap_.end())
    {
        Span* nextSpan = nextIt->second;
        
        // 1. 首先检查nextSpan是否在空闲链表中
        bool found = false;
        auto& nextList = freeSpans_[nextSpan->numPages];
        
        // 检查nextSpan是否是头节点
        if (nextList == nextSpan)
        {
            nextList = nextSpan->next;  // 从链表里摘掉
            found = true;
        }
        else if (nextList) // 否则在链表里找它
        {
            Span* prev = nextList;
            while (prev->next)
            {
                if (prev->next == nextSpan)
                {   
                    // 将nextSpan从空闲链表中移除
                    prev->next = nextSpan->next;
                    found = true;
                    break;
                }
                prev = prev->next;
            }
        }

        // 2. 只有在找到nextSpan的情况下才进行合并
        if (found)
        {
            // 合并span
            span->numPages += nextSpan->numPages;
            spanMap_.erase(nextAddr);
            delete nextSpan;
        }
    }

    // 将合并后的span通过头插法插入空闲列表
    auto& list = freeSpans_[span->numPages];
    span->next = list;
    list = span;
}

void* PageCache::systemAlloc(size_t numPages)
{
    size_t size = numPages * PAGE_SIZE;

    // 使用mmap分配内存
    void* ptr = mmap(nullptr, size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    /*
        这里调用 Linux 系统调用 mmap 向内核要内存。参数解释：
        nullptr → 让内核自己决定这块内存映射到哪里（不强制指定地址）。
        size → 映射的字节数（就是上面算出来的总大小）。
        PROT_READ | PROT_WRITE → 这块内存允许 读 + 写。
        MAP_PRIVATE → 这块内存是私有的，写入不会影响别人。
        MAP_ANONYMOUS → 不是基于文件的映射（纯粹是内存，不依赖磁盘文件）。
        -1, 0 → 因为是匿名映射，不需要文件描述符，直接传 -1 和 0。
    */
    if (ptr == MAP_FAILED) return nullptr;

    // 清零内存
    memset(ptr, 0, size);
    //把新申请的内存 全部清零。这样保证分配出去的内存是“干净的”，不会有随机垃圾数据。
    return ptr;
}

} // namespace memoryPool