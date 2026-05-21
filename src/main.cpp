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
    double predictedExecutionTime;
    double score;
};

struct Compare {
    bool operator()(const Task& a, const Task& b) {
     return a.score<b.score;
    }
};

enum SchedulingPolicy{
    PRIORITY,
    EDF,
    SCORE
};
class Scheduler{
   
    private :
        priority_queue<Task,vector<Task>,Compare>pq;
         SchedulingPolicy policy;
  
    public :
      Scheduler(SchedulingPolicy p){
        policy =p;
    }
    double calculateScore(const Task& task){
       return 10.0 * task.priority - task.deadline - task.predictedExecutionTime;
    }
    void addTask(Task task){
       
        if (policy ==PRIORITY){
            task.score=task.priority;
        }
        else if (policy==EDF){
            task.score=-task.deadline;
        }
        else if(policy ==SCORE){
            task.score=calculateScore(task);

        }
        pq.push(task);
    }
    void run(){
        ofstream file("execution_logs.csv");
        file<<"TaskID,Name,Priority,Deadline,EstimatedTime,ActualTime\n";
        while(!pq.empty()){
            Task currentTask = pq.top();
            pq.pop();
            auto start = clock();
            cout << "Running Task ID: " << currentTask.id <<
             " | Priority: " << currentTask.priority <<
            " |deadline "<<currentTask.deadline
            << "| predicted time :"<<currentTask.predictedExecutionTime
             << " Score: " << currentTask.score << endl;
            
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
    Scheduler s(EDF);

    s.addTask({1, 10, 5,"load file",20,5.0});
    s.addTask({2, 5, 3,"send email",15,3.0});
    s.addTask({3, 20, 2,"render video",10,2.0});
    s.addTask({4,10,3,"check",5,3.0});

    s.run();
}
    
