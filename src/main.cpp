#include <bits/stdc++.h>
#include <windows.h>
#include <fstream>
#include<thread>
#include <mutex>
#include <condition_variable>
using namespace std;


struct Task {
    int id;
    int priority;
    int executionTime;
    string name;
    int deadline;
    double predictedExecutionTime;
    double score;
    chrono::steady_clock::time_point arrivalTime;
chrono::steady_clock::time_point startTime;
chrono::steady_clock::time_point endTime;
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
         vector<thread>workers;
         int numthreads;
         mutex mtx;
         condition_variable cv;
         bool stop = false;
         unordered_map<string, pair<double,int>> history;
  
    public :
      Scheduler(SchedulingPolicy p,int threads){
        policy =p;
        numthreads=threads;
        
  ifstream check("../execution_logs.csv");

    if(!check.good())
    {
          check.close();

        ofstream file("../execution_logs.csv");
    file << "TaskID,"
         << "TaskName,"
         << "WorkerID,"
         << "Priority,"
         << "Deadline,"
         << "PredictedExecutionTime,"
         << "ActualExecutionTime,"
         << "WaitTime,"
         << "TurnaroundTime"
         << endl;

    file.close();
    }
    else
{
    check.close();
}
    loadHistory();
}
    double calculateScore(const Task& task){
       return 10.0 * task.priority - task.deadline - task.predictedExecutionTime;
    }
   void loadHistory()
{
    ifstream file("../execution_logs.csv");

    if(!file.is_open())
    {
        return;
    }

    string line;

    // Skip header
    getline(file, line);

    while(getline(file, line))
    {
        stringstream ss(line);

string id;
string taskName;
string workerId;
string priority;
string deadline;
string predicted;
string actual;
string wait;
string turnaround;

getline(ss, id, ',');
getline(ss, taskName, ',');
getline(ss, workerId, ',');
getline(ss, priority, ',');
getline(ss, deadline, ',');
getline(ss, predicted, ',');
getline(ss, actual, ',');
getline(ss, wait, ',');
getline(ss, turnaround, ',');
double actualTime = stod(actual);

history[taskName].first += actualTime;
history[taskName].second++;
    }

    file.close();
}
 void workerThread(int workerId){

    while(true){

        unique_lock<mutex> lock(mtx); //thread acquire mutex
        //one acces at any time other htread need to wait

      while(pq.empty() && !stop){
            cv.wait(lock); //wait until there is a task or stop signal
        }
        if(stop && pq.empty()){
            return; //exit thread if stop signal and no tasks
        }
        Task currentTask = pq.top();
        pq.pop();

        lock.unlock();
        //applied before sleep as this will block all thread they will go to sleep

   
currentTask.startTime = chrono::steady_clock::now();
//the time when the task starts execution

     cout << "Worker "
             << workerId
             << " running "
             << currentTask.name
             << endl;
        Sleep(currentTask.executionTime * 1000);
currentTask.endTime = chrono::steady_clock::now();
auto waitTime = chrono::duration_cast<chrono::seconds>(
    currentTask.startTime - currentTask.arrivalTime
).count();

auto executionDuration = chrono::duration_cast<chrono::seconds>(
    currentTask.endTime - currentTask.startTime
).count();

auto turnaroundTime = chrono::duration_cast<chrono::seconds>(
    currentTask.endTime - currentTask.arrivalTime
).count();
{
        lock_guard<mutex> lock(mtx); //lock the mutex to safely write to the file
        ofstream file("../execution_logs.csv", ios::app);

file << currentTask.id << ","
     << currentTask.name << ","
     << workerId << ","
     << currentTask.priority << ","
     << currentTask.deadline << ","
     << currentTask.predictedExecutionTime << ","
     << executionDuration << ","
     << waitTime << ","
     << turnaroundTime << endl;


    history[currentTask.name].first += executionDuration;
history[currentTask.name].second++;
file.close();
    }
cout << "Worker "
     << workerId
     << " finished "
     << currentTask.name
     << endl;

    }
   
}

    void addTask(Task task){
        if(history.find(task.name) != history.end())
{
    task.predictedExecutionTime =
        history[task.name].first / history[task.name].second;
        cout << "Predicted time for "
     << task.name
     << " = "
     << task.predictedExecutionTime
     << " sec" << endl;
}
else
{
    task.predictedExecutionTime = task.executionTime;
    cout << "No history found for "
     << task.name
     << ". Using execution time as prediction." << endl;
}

        if (policy ==PRIORITY){
            task.score=task.priority;
        }
        else if (policy==EDF){
            task.score=-task.deadline;
        }
        else if(policy ==SCORE){
            task.score=calculateScore(task);

        }
        {      
            lock_guard<mutex>lock (mtx);
                 if(stop){
            cout<<"cant do system is shutting down"<<endl;
            return;
        }

       task.arrivalTime = chrono::steady_clock::now();
        pq.push(task);
    }
        cv.notify_one(); //notify one waiting thread that a new task is available
    }
    void startWorkers()
{
    for (int i = 0; i < numthreads; i++) {
        workers.push_back(
            thread(&Scheduler::workerThread, this, i)
        );
    }
}
  
    void joinAll()
{
    for(auto& t : workers)
    {
        t.join();
    }
}
void shutdown(){
    {lock_guard<mutex>lock(mtx);//lock the mutex to safely update the stop flag
    stop=true;}//"Because stop is shared state accessed by multiple threads. Without synchronization, a worker may read it while another thread writes it, causing a data race."
    cv.notify_all();//notify all waiting threads to wake up and check the stop flag
}
void run()
{
    startWorkers();
    joinAll();
}
       
};


int main()
{
    Scheduler s(EDF,2);

    s.startWorkers();
    Sleep(3000);
    s.addTask({1, 10, 12,"load file",20,5.0});
    s.addTask({2, 5, 3,"send email",15,3.0});
    s.addTask({3, 20, 2,"render video",10,2.0});
    s.addTask({4,10,3,"check",5,3.0});

    s.shutdown();

    s.joinAll();
}  
