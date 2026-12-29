"""Independent valid samples for measurement and real-time delivery checks."""
import copy


def passing_round():
    device=dict(temperature=65,thermalLimit=87,gpuUtilization=0,
        thermalSlowdown={'hardware':False,'software':False})
    return dict(gpu={'p95': 16.6}, cpu={'p95': 8}, physics={'p95': 2},
        samples=1800, warmup=300, peakWorkingSetBytes=2*1024**3,
        allocator={'deviceLocalPeakBytes': 1.5*1024**3},
        initialDevice=copy.deepcopy(device), environment=dict(schemaVersion=1,
            policy=dict(idleSeconds=10,temperatureRange=4,maxIdleUtilization=10,startHeadroom=2),
            startup=[dict(copy.deepcopy(device),seconds=s) for s in (0,5,10)],final=copy.deepcopy(device)),
        workingSetSamplesBytes=[100]*9+[105],
        stableWorkingSetGrowth=.05)


def passing_delivery():
    return dict(environment=passing_round()['environment'],actualSeconds=1801,realTime=True,frames=108000,exitCode=0,
        validationErrors=0,released=True,scriptErrors=[],presentationErrors=[],loadErrors=[],
        switches=12,restarts=12,windowChecks=dict(minimized=True,restored=True,resized=True,finalExtent=[1920,1080]),
        gpu=dict(p95=4),cpu=dict(p95=3),physics=dict(p95=1),
        periodicCpu=dict(p95=3),periodicPhysics=dict(p95=1),
        commitExtra=dict(p99=4),commitFrame=dict(p99=12),
        gpuWindows=[dict(p95=4)],residencyGrowth=dict(buffers=0,images=0,bufferBytes=0,imageBytes=0),
        workingSetGrowth=.02,peakWorkingSetBytes=300_000_000,deviceLocalPeakBytes=200_000_000)
