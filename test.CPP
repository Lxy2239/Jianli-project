#include<iostream>
#include<thread>



int main(){
    std::thread t1([](int count){
        for(int i=0;i<count;++i){
            std::cout<<i<<"is"<<i<<std::endl;
        }
    },5 );
    t1.join();
    return 0;


}