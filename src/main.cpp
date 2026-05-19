#include <bits/stdc++.h>
#include <windows.h>
#include <fstream>
using namespace std;


struct Task {
    int id;
    int priority;
    int executionTime;
    string name;
    int deadline;
};

struct Compare {
    bool operator()(const Task& a, const Task& b) {
        if(a.priority == b.priority) {
            return a.deadline > b.deadline; // Earlier deadline has higher priority
        }
        return a.priority < b.priority; // Higher priority value has higher priority
    }
};


class Scheduler{
    private :
        priority_queue<Task,vector<Task>,Compare>pq;
    public :
    void addTask(Task task){
        pq.push(task);
    }
    void run(){
        ofstream file("execution_logs.csv");
        file<<"TaskID,Name,Priority,Deadline,EstimatedTime,ActualTime\n";
        while(!pq.empty()){
            Task currentTask = pq.top();
            pq.pop();
            auto start = clock();
            cout << "Running Task ID: " << currentTask.id << " | Priority: " << currentTask.priority 
         <<" |deadline "<<currentTask.deadline<< endl;
             Sleep(currentTask.executionTime * 1000);

             auto end = clock();

             double actual_time = double(end-start)/CLOCKS_PER_SEC;
   cout << "Finished Task " << currentTask.name << "|Actual exec time "<<actual_time<< endl<<endl;
          file << currentTask.id << ","
     << currentTask.name << ","
     << currentTask.priority << ","
     << currentTask.deadline << ","
     << currentTask.executionTime << ","
     << actual_time << "\n";
}
        file.close();
    }
       
};

int main() {
    Scheduler s;

    s.addTask({1, 10, 5,"load file",20});
    s.addTask({2, 5, 3,"send email",15});
    s.addTask({3, 20, 2,"render video",10});
    s.addTask({4,10,3,"check",5});

    s.run();
}
    
