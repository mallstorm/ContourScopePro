#include "contour/dish_sensor_win.hpp"
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.devices.sensors.h>
#include <cmath>
#include <cwchar>
#include <stdexcept>
namespace contour {
namespace {
namespace S=ABI::Windows::Devices::Sensors;
template<class T>struct Com{T* p=nullptr;~Com(){if(p)p->Release();}T** put(){if(p){p->Release();p=nullptr;}return &p;}T* operator->()const{return p;}explicit operator bool()const{return p!=nullptr;}};
struct Apartment{bool uninit=false;Apartment(){auto hr=RoInitialize(RO_INIT_MULTITHREADED);if(SUCCEEDED(hr))uninit=true;else if(hr!=RPC_E_CHANGED_MODE)throw std::runtime_error("Датчики Windows: ошибка WinRT");}~Apartment(){if(uninit)RoUninitialize();}};
struct HString{HSTRING value{};explicit HString(const wchar_t* text){if(FAILED(WindowsCreateString(text,static_cast<UINT32>(wcslen(text)),&value)))throw std::runtime_error("Датчики Windows: имя класса не создано");}~HString(){if(value)WindowsDeleteString(value);}};
template<class T>bool activate(Com<T>& out,const wchar_t* name){HString cls(name);return SUCCEEDED(RoGetActivationFactory(cls.value,__uuidof(T),reinterpret_cast<void**>(out.put())))&&out;}
bool fresh(ABI::Windows::Foundation::DateTime timestamp){
    FILETIME now{};GetSystemTimeAsFileTime(&now);ULARGE_INTEGER value{};value.LowPart=now.dwLowDateTime;value.HighPart=now.dwHighDateTime;
    if(timestamp.UniversalTime<=0)return false;auto t=static_cast<unsigned long long>(timestamp.UniversalTime);
    return t<=value.QuadPart&&value.QuadPart-t<=100000000ull; // 10 seconds, no stale fabricated heading.
}
bool range(double x,double low,double high){return std::isfinite(x)&&x>=low&&x<=high;}
}
DishSensorSnapshot read_dish_sensors(){
    Apartment apartment;DishSensorSnapshot out;
    Com<S::ICompassStatics> compass_factory;out.compass_api=activate(compass_factory,L"Windows.Devices.Sensors.Compass");
    if(out.compass_api){Com<S::ICompass> sensor;if(SUCCEEDED(compass_factory->GetDefault(sensor.put()))&&sensor){
        out.compass_present=true;Com<S::ICompassReading> reading;if(SUCCEEDED(sensor->GetCurrentReading(reading.put()))&&reading){
            ABI::Windows::Foundation::DateTime ts{};if(SUCCEEDED(reading->get_Timestamp(&ts))&&fresh(ts)){
                double magnetic=0;if(SUCCEEDED(reading->get_HeadingMagneticNorth(&magnetic))&&range(magnetic,0,360))out.magnetic_heading=magnetic;
                Com<__FIReference_1_double> value;if(SUCCEEDED(reading->get_HeadingTrueNorth(value.put()))&&value){double heading=0;if(SUCCEEDED(value->get_Value(&heading))&&range(heading,0,360))out.true_heading=heading;}
            }
        }
    }}
    Com<S::IInclinometerStatics> inc_factory;out.inclinometer_api=activate(inc_factory,L"Windows.Devices.Sensors.Inclinometer");
    if(out.inclinometer_api){Com<S::IInclinometer> sensor;if(SUCCEEDED(inc_factory->GetDefault(sensor.put()))&&sensor){
        out.inclinometer_present=true;Com<S::IInclinometerReading> reading;if(SUCCEEDED(sensor->GetCurrentReading(reading.put()))&&reading){
            ABI::Windows::Foundation::DateTime ts{};if(SUCCEEDED(reading->get_Timestamp(&ts))&&fresh(ts)){
                float pitch=0,roll=0,yaw=0;if(SUCCEEDED(reading->get_PitchDegrees(&pitch))&&range(pitch,-360,360))out.pitch=pitch;
                if(SUCCEEDED(reading->get_RollDegrees(&roll))&&range(roll,-360,360))out.roll=roll;
                if(SUCCEEDED(reading->get_YawDegrees(&yaw))&&range(yaw,-360,360))out.yaw=yaw;
            }
        }
    }}
    out.note="Это ориентация корпуса Windows, не калиброванной антенны. Без истинного севера и поверки осей наведение не подтверждено.";return out;
}
}
