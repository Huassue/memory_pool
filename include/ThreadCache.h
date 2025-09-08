#pragma once
#include "Common.h"

namespace zyx_memoryPool 
{

// 线程本地缓存
class ThreadCache
{
public:
    static ThreadCache* getInstance()
    {
        static thread_local ThreadCache instance;  // thread_local 每个线程一个单例，而 CentralCache 是 进程唯一单例。
        return &instance;
    }

    void* allocate(size_t size);
    void deallocate(void* ptr, size_t size);
private:
    ThreadCache() 
    {
        // 初始化自由链表和大小统计
        freeList_.fill(nullptr);
        freeListSize_.fill(0);
    }
    
    // 从中心缓存获取内存
    void* fetchFromCentralCache(size_t index);
    // 归还内存到中心缓存
    void returnToCentralCache(void* start, size_t size);

    bool shouldReturnToCentralCache(size_t index);
private:
    // 每个线程的自由链表数组，存放每个大小类别（对应 index）的空闲内存块链表头指针
    std::array<void*, FREE_LIST_SIZE>  freeList_;     //长度为 FREE_LIST_SIZE 的数组，数组元素类型是 void*
    std::array<size_t, FREE_LIST_SIZE> freeListSize_; // 自由链表大小统计，记录每个自由链表当前有多少个空闲块
};

} // namespace memoryPool