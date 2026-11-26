#include "stdafx.h"
#include "auto_start_helper.h"

#include <Lmcons.h>

#include <comdef.h>
#include <taskschd.h>
#include "SimpleXML.h"
# pragma comment(lib, "taskschd.lib")

// Helper macros from wix.
// TODO: use "s" and "..." parameters to report errors from these functions.
#define ExitOnFailure(x, s, ...) \
    if (FAILED(x))               \
    {                            \
        goto LExit;              \
    }
#define ExitWithLastError(x, s, ...)       \
    {                                      \
        DWORD Dutil_er = ::GetLastError(); \
        x = HRESULT_FROM_WIN32(Dutil_er);  \
        if (!FAILED(x))                    \
        {                                  \
            x = E_FAIL;                    \
        }                                  \
        goto LExit;                        \
    }
#define ExitFunction() \
    {                  \
        goto LExit;    \
    }

const DWORD USERNAME_DOMAIN_LEN = DNLEN + UNLEN + 2; // Domain Name + '\' + User Name + '\0'
const DWORD USERNAME_LEN = UNLEN + 1; // User Name + '\0'

bool create_auto_start_task_for_this_user(bool runElevated)
{
    HRESULT hr = S_OK;

    WCHAR username_domain[USERNAME_DOMAIN_LEN] = {};
    WCHAR username[USERNAME_LEN] = {};
    WCHAR wszExecutablePath[MAX_PATH] = {};

    DWORD username_length = 0;
    DWORD domain_length = 0;
    DWORD executable_path_length = 0;

    std::wstring wstrTaskName;

    ITaskService* pService = NULL;
    ITaskFolder* pTaskFolder = NULL;
    ITaskDefinition* pTask = NULL;
    IRegistrationInfo* pRegInfo = NULL;
    ITaskSettings* pSettings = NULL;
    ITriggerCollection* pTriggerCollection = NULL;
    IRegisteredTask* pRegisteredTask = NULL;

    // ------------------------------------------------------
    // Get the Domain/Username for the trigger.

    username_length = GetEnvironmentVariableW(
        L"USERNAME", username, USERNAME_LEN);

    if (username_length == 0)
    {
        ExitWithLastError(hr, "Getting username failed: %x", hr);
    }

    if (username_length >= USERNAME_LEN)
    {
        hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        ExitOnFailure(hr, "Username buffer is too small: %x", hr);
    }

    domain_length = GetEnvironmentVariableW(
        L"USERDOMAIN", username_domain, USERNAME_DOMAIN_LEN);

    if (domain_length == 0)
    {
        ExitWithLastError(hr, "Getting the user's domain failed: %x", hr);
    }

    if (domain_length >= USERNAME_DOMAIN_LEN)
    {
        hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        ExitOnFailure(hr, "User domain buffer is too small: %x", hr);
    }

    // Append the domain separator and username.
    if (wcscat_s(username_domain, USERNAME_DOMAIN_LEN, L"\\") != 0)
    {
        hr = E_FAIL;
        ExitOnFailure(hr, "Cannot append domain separator: %x", hr);
    }

    if (wcscat_s(username_domain, USERNAME_DOMAIN_LEN, username) != 0)
    {
        hr = E_FAIL;
        ExitOnFailure(hr, "Cannot append username to domain: %x", hr);
    }

    // Task Name.
    wstrTaskName = L"Autorun for ";
    wstrTaskName += username;

    // Get the executable path.
    executable_path_length = GetModuleFileNameW(
        NULL, wszExecutablePath, MAX_PATH);

    if (executable_path_length == 0)
    {
        ExitWithLastError(hr, "Getting executable path failed: %x", hr);
    }

    if (executable_path_length >= MAX_PATH)
    {
        hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        ExitOnFailure(hr, "Executable path is too long: %x", hr);
    }

    // ------------------------------------------------------
    // Create an instance of the Task Service.
    hr = CoCreateInstance(CLSID_TaskScheduler,
                          NULL,
                          CLSCTX_INPROC_SERVER,
                          IID_ITaskService,
                          (void**)&pService);
    ExitOnFailure(hr, "Failed to create an instance of ITaskService: %x", hr);
    if (pService == NULL)
    {
        hr = E_POINTER;
        ExitOnFailure(hr, "Task service pointer is NULL after CoCreateInstance");
    }
    // Connect to the task service.
    hr = pService->Connect(_variant_t(), _variant_t(), _variant_t(), _variant_t());
    ExitOnFailure(hr, "ITaskService::Connect failed: %x", hr);
    // ------------------------------------------------------
    // Get the TrafficMonitor task folder.
    // Create it only if it does not exist.
    hr = pService->GetFolder(_bstr_t(L"\\TrafficMonitor"), &pTaskFolder);

    if (hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))
    {
        // The TrafficMonitor folder does not exist.
        ITaskFolder* pRootFolder = NULL;

        hr = pService->GetFolder(_bstr_t(L"\\"), &pRootFolder);
        if (FAILED(hr))
        {
            if (pRootFolder != NULL)
            {
                pRootFolder->Release();
                pRootFolder = NULL;
            }

            ExitOnFailure(hr, "Cannot get Root Folder pointer: %x", hr);
        }

        if (pRootFolder == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Root Folder pointer is NULL: %x", hr);
        }

        hr = pRootFolder->CreateFolder(
            _bstr_t(L"TrafficMonitor"),
            _variant_t(L""),
            &pTaskFolder);

        pRootFolder->Release();
        pRootFolder = NULL;

        ExitOnFailure(hr, "Cannot create TrafficMonitor task folder: %x", hr);
    }
    else
    {
        // Any other error must stop the operation.
        ExitOnFailure(hr, "Cannot get TrafficMonitor task folder: %x", hr);
    }

    // Check whether the task already exists.
    // If it exists, continue and update it.
    // If it does not exist, continue and create it.
    {
        if (pTaskFolder == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "TrafficMonitor task folder pointer is NULL");
        }
        IRegisteredTask* pExistingRegisteredTask = NULL;

        hr = pTaskFolder->GetTask(
            _bstr_t(wstrTaskName.c_str()),
            &pExistingRegisteredTask);

        if (SUCCEEDED(hr))
        {
            if (pExistingRegisteredTask == NULL)
            {
                hr = E_POINTER;
                ExitOnFailure(hr, "GetTask returned a NULL task pointer");
            }

            // The task exists. Release the interface and continue
            // building the complete task definition.
            pExistingRegisteredTask->Release();
            pExistingRegisteredTask = NULL;

            hr = S_OK;
        }
        else if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        {
            // The task does not exist. Continue and create it.
            if (pExistingRegisteredTask != NULL)
            {
                pExistingRegisteredTask->Release();
                pExistingRegisteredTask = NULL;
            }

            hr = S_OK;
        }
        else
        {
            // An unexpected error occurred. Stop the operation.
            if (pExistingRegisteredTask != NULL)
            {
                pExistingRegisteredTask->Release();
                pExistingRegisteredTask = NULL;
            }

            ExitOnFailure(hr, "Checking whether the task exists failed");
        }
    }

    // Create the task builder object to create the task.
    hr = pService->NewTask(0, &pTask);
    ExitOnFailure(hr, "Failed to create a task definition: %x", hr);

    if (pTask == NULL)
    {
        hr = E_POINTER;
        ExitOnFailure(hr, "NewTask returned a NULL task pointer");
    }
    // ------------------------------------------------------
    // Get the registration info for setting the identification.
    hr = pTask->get_RegistrationInfo(&pRegInfo);
    ExitOnFailure(hr, "Cannot get identification pointer: %x", hr);

    if (pRegInfo == NULL)
    {
        hr = E_POINTER;
        ExitOnFailure(hr, "RegistrationInfo pointer is NULL");
    }

    hr = pRegInfo->put_Author(_bstr_t(username_domain));
    ExitOnFailure(hr, "Cannot put identification info: %x", hr);

    // ------------------------------------------------------
    // Create the settings for the task
    hr = pTask->get_Settings(&pSettings);
    ExitOnFailure(hr, "Cannot get settings pointer: %x", hr);

    if (pSettings == NULL)
    {
        hr = E_POINTER;
        ExitOnFailure(hr, "Settings pointer is NULL");
    }
    hr = pSettings->put_StartWhenAvailable(VARIANT_FALSE);
    ExitOnFailure(hr, "Cannot put_StartWhenAvailable setting info: %x", hr);
    hr = pSettings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
    ExitOnFailure(hr, "Cannot put_StopIfGoingOnBatteries setting info: %x", hr);
    hr = pSettings->put_ExecutionTimeLimit(_bstr_t(L"PT0S")); //Unlimited
    ExitOnFailure(hr, "Cannot put_ExecutionTimeLimit setting info: %x", hr);
    hr = pSettings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
    ExitOnFailure(hr, "Cannot put_DisallowStartIfOnBatteries setting info: %x", hr);

    // ------------------------------------------------------
    // Get the trigger collection to insert the logon trigger.
    hr = pTask->get_Triggers(&pTriggerCollection);
    ExitOnFailure(hr, "Cannot get trigger collection: %x", hr);

    if (pTriggerCollection == NULL)
    {
        hr = E_POINTER;
        ExitOnFailure(hr, "Trigger collection pointer is NULL");
    }
    // Add the logon trigger to the task.
    {
        ITrigger* pTrigger = NULL;
        ILogonTrigger* pLogonTrigger = NULL;

        hr = pTriggerCollection->Create(TASK_TRIGGER_LOGON, &pTrigger);
        if (FAILED(hr))
        {
            if (pTrigger != NULL)
            {
                pTrigger->Release();
                pTrigger = NULL;
            }

            ExitOnFailure(hr, "Cannot create the trigger: %x", hr);
        }

        if (pTrigger == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Trigger pointer is NULL");
        }

        hr = pTrigger->QueryInterface(
            IID_ILogonTrigger, (void**)&pLogonTrigger);

        pTrigger->Release();
        pTrigger = NULL;

        if (FAILED(hr))
        {
            if (pLogonTrigger != NULL)
            {
                pLogonTrigger->Release();
                pLogonTrigger = NULL;
            }

            ExitOnFailure(hr, "QueryInterface call failed for ILogonTrigger: %x", hr);
        }

        if (pLogonTrigger == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Logon trigger pointer is NULL");
        }

        // Set the trigger ID.
        hr = pLogonTrigger->put_Id(_bstr_t(L"Trigger1"));
        if (FAILED(hr))
        {
            pLogonTrigger->Release();
            pLogonTrigger = NULL;

            ExitOnFailure(hr, "Cannot set logon trigger ID: %x", hr);
        }

        // Timing issues may make explorer not be started when the task runs.
        // Add a little delay to mitigate this.
        hr = pLogonTrigger->put_Delay(_bstr_t(L"PT03S"));
        if (FAILED(hr))
        {
            pLogonTrigger->Release();
            pLogonTrigger = NULL;

            ExitOnFailure(hr, "Cannot set logon trigger delay: %x", hr);
        }

        // Define the user. The task will execute when the user logs on.
        // The specified user must be a user on this computer.
        hr = pLogonTrigger->put_UserId(_bstr_t(username_domain));

        pLogonTrigger->Release();
        pLogonTrigger = NULL;

        ExitOnFailure(hr, "Cannot add user ID to logon trigger: %x", hr);
    }

    // ------------------------------------------------------
    // Add an Action to the task. This task will execute the path passed to this custom action.
    {
        IActionCollection* pActionCollection = NULL;
        IAction* pAction = NULL;
        IExecAction* pExecAction = NULL;

        // Get the task action collection pointer.
        hr = pTask->get_Actions(&pActionCollection);
        if (FAILED(hr))
        {
            if (pActionCollection != NULL)
            {
                pActionCollection->Release();
                pActionCollection = NULL;
            }

            ExitOnFailure(hr, "Cannot get Action collection pointer: %x", hr);
        }

        if (pActionCollection == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Action collection pointer is NULL");
        }

        // Create the action, specifying that it is an executable action.
        hr = pActionCollection->Create(TASK_ACTION_EXEC, &pAction);

        pActionCollection->Release();
        pActionCollection = NULL;

        if (FAILED(hr))
        {
            if (pAction != NULL)
            {
                pAction->Release();
                pAction = NULL;
            }

            ExitOnFailure(hr, "Cannot create the action: %x", hr);
        }

        if (pAction == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Action pointer is NULL");
        }

        // Query for the executable task interface.
        hr = pAction->QueryInterface(
            IID_IExecAction, (void**)&pExecAction);

        pAction->Release();
        pAction = NULL;

        if (FAILED(hr))
        {
            if (pExecAction != NULL)
            {
                pExecAction->Release();
                pExecAction = NULL;
            }

            ExitOnFailure(hr, "QueryInterface call failed for IExecAction: %x", hr);
        }

        if (pExecAction == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Executable action pointer is NULL");
        }

        // Set the path of the executable to TrafficMonitor.
        hr = pExecAction->put_Path(_bstr_t(wszExecutablePath));

        pExecAction->Release();
        pExecAction = NULL;

        ExitOnFailure(hr, "Cannot set path of executable: %x", hr);
    }


    // ------------------------------------------------------
    // Create the principal for the task.
    {
        IPrincipal* pPrincipal = NULL;

        hr = pTask->get_Principal(&pPrincipal);
        if (FAILED(hr))
        {
            if (pPrincipal != NULL)
                pPrincipal->Release();

            ExitOnFailure(hr, "Cannot get principal pointer: %x", hr);
        }

        if (pPrincipal == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Principal pointer is NULL");
        }

        // Set up principal information.
        hr = pPrincipal->put_Id(_bstr_t(L"Principal1"));
        if (FAILED(hr))
        {
            pPrincipal->Release();
            pPrincipal = NULL;

            ExitOnFailure(hr, "Cannot set principal ID: %x", hr);
        }

        hr = pPrincipal->put_UserId(_bstr_t(username_domain));
        if (FAILED(hr))
        {
            pPrincipal->Release();
            pPrincipal = NULL;

            ExitOnFailure(hr, "Cannot set principal user ID: %x", hr);
        }

        hr = pPrincipal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        if (FAILED(hr))
        {
            pPrincipal->Release();
            pPrincipal = NULL;

            ExitOnFailure(hr, "Cannot set principal logon type: %x", hr);
        }

        if (runElevated)
        {
            hr = pPrincipal->put_RunLevel(
                _TASK_RUNLEVEL::TASK_RUNLEVEL_HIGHEST);
        }
        else
        {
            hr = pPrincipal->put_RunLevel(
                _TASK_RUNLEVEL::TASK_RUNLEVEL_LUA);
        }

        pPrincipal->Release();
        pPrincipal = NULL;

        ExitOnFailure(hr, "Cannot set principal run level: %x", hr);
    }
    // ------------------------------------------------------
    //  Save the task in the TrafficMonitor folder.
    {
        _variant_t SDDL_FULL_ACCESS_FOR_EVERYONE = L"D:(A;;FA;;;WD)";
        hr = pTaskFolder->RegisterTaskDefinition(
            _bstr_t(wstrTaskName.c_str()),
            pTask,
            TASK_CREATE_OR_UPDATE,
            _variant_t(username_domain),
            _variant_t(),
            TASK_LOGON_INTERACTIVE_TOKEN,
            SDDL_FULL_ACCESS_FOR_EVERYONE,
            &pRegisteredTask);
        ExitOnFailure(hr, "Error saving the Task : %x", hr);

        if (pRegisteredTask == NULL)
        {
            hr = E_POINTER;
            ExitOnFailure(hr, "Registered task pointer is NULL");
        }
    }

LExit:
    if (pService)
        pService->Release();
    if (pTaskFolder)
        pTaskFolder->Release();
    if (pTask)
        pTask->Release();
    if (pRegInfo)
        pRegInfo->Release();
    if (pSettings)
        pSettings->Release();
    if (pTriggerCollection)
        pTriggerCollection->Release();
    if (pRegisteredTask)
        pRegisteredTask->Release();

    return (SUCCEEDED(hr));
}


bool delete_auto_start_task_for_this_user()
{
    HRESULT hr = S_OK;

    WCHAR username[USERNAME_LEN] = {};
    std::wstring wstrTaskName;

    ITaskService* pService = NULL;
    ITaskFolder* pTaskFolder = NULL;
    IRegisteredTask* pExistingRegisteredTask = NULL;

    const wchar_t* failed_operation = nullptr;

    // Get the username.
    DWORD username_length = GetEnvironmentVariable(
        L"USERNAME", username, USERNAME_LEN);

    if (username_length == 0 || username_length >= USERNAME_LEN)
    {
        DWORD error = (username_length == 0)
            ? GetLastError()
            : ERROR_INSUFFICIENT_BUFFER;

        hr = HRESULT_FROM_WIN32(error);
        if (hr == S_OK)
            hr = E_FAIL;

        failed_operation = L"GetEnvironmentVariable(USERNAME)";
        goto LExit;
    }

    // Task name.
    wstrTaskName = L"Autorun for ";
    wstrTaskName += username;

    // Create an instance of the Task Service.
    hr = CoCreateInstance(
        CLSID_TaskScheduler,
        NULL,
        CLSCTX_INPROC_SERVER,
        IID_ITaskService,
        (void**)&pService);

    if (FAILED(hr))
    {
        failed_operation = L"CoCreateInstance(ITaskService)";
        goto LExit;
    }

    // Connect to the task service.
    hr = pService->Connect(
        _variant_t(), _variant_t(), _variant_t(), _variant_t());

    if (FAILED(hr))
    {
        failed_operation = L"ITaskService::Connect";
        goto LExit;
    }

    // Get the TrafficMonitor task folder.
    hr = pService->GetFolder(
        _bstr_t(L"\\TrafficMonitor"), &pTaskFolder);

    if (FAILED(hr))
    {
        // Preserve the original behavior:
        // If the folder cannot be opened, treat it as no task to delete.
        hr = S_OK;
        goto LExit;
    }

    // Find the task.
    hr = pTaskFolder->GetTask(
        _bstr_t(wstrTaskName.c_str()),
        &pExistingRegisteredTask);

    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
    {
        // The task does not exist, so there is nothing to delete.
        // Treat this as a successful deletion.
        hr = S_OK;
        goto LExit;
    }

    if (FAILED(hr))
    {
        failed_operation = L"ITaskFolder::GetTask";
        goto LExit;
    }

    // Delete the task.
    hr = pTaskFolder->DeleteTask(
        _bstr_t(wstrTaskName.c_str()), 0);

    if (FAILED(hr))
    {
        failed_operation = L"ITaskFolder::DeleteTask";
        goto LExit;
    }

LExit:

    // Release COM interfaces.
    if (pExistingRegisteredTask)
        pExistingRegisteredTask->Release();

    if (pTaskFolder)
        pTaskFolder->Release();

    if (pService)
        pService->Release();

    // Display diagnostic information only on failure.
    if (failed_operation != nullptr)
    {
        WCHAR message[1024] = {};

        swprintf_s(
            message,
            L"TrafficMonitor task deletion failed.\n\n"
            L"Operation: %s\n"
            L"Task folder: \\TrafficMonitor\n"
            L"Task name: %s\n"
            L"HRESULT: 0x%08lX",
            failed_operation,
            wstrTaskName.c_str(),
            static_cast<unsigned long>(hr));

        MessageBoxW(
            NULL,
            message,
            L"Auto-start Diagnostic",
            MB_OK | MB_ICONERROR);
    }

    return SUCCEEDED(hr);
}


bool is_auto_start_task_active_for_this_user(std::wstring* path)
{
    HRESULT hr = S_OK;

    WCHAR username[USERNAME_LEN];
    std::wstring wstrTaskName;

    ITaskService* pService = NULL;
    ITaskFolder* pTaskFolder = NULL;

    bool command_path_match{};

    // ------------------------------------------------------
    // Get the Username for the task.
    if (!GetEnvironmentVariable(L"USERNAME", username, USERNAME_LEN))
    {
        ExitWithLastError(hr, "Getting username failed: %x", hr);
    }

    // Task Name.
    wstrTaskName = L"Autorun for ";
    wstrTaskName += username;

    // ------------------------------------------------------
    // Create an instance of the Task Service.
    hr = CoCreateInstance(CLSID_TaskScheduler,
                          NULL,
                          CLSCTX_INPROC_SERVER,
                          IID_ITaskService,
                          (void**)&pService);
    ExitOnFailure(hr, "Failed to create an instance of ITaskService: %x", hr);

    // Connect to the task service.
    hr = pService->Connect(_variant_t(), _variant_t(), _variant_t(), _variant_t());
    ExitOnFailure(hr, "ITaskService::Connect failed: %x", hr);

    // ------------------------------------------------------
    // Get the TrafficMonitor task folder.
    hr = pService->GetFolder(_bstr_t(L"\\TrafficMonitor"), &pTaskFolder);
    ExitOnFailure(hr, "ITaskFolder doesn't exist: %x", hr);

    // ------------------------------------------------------
    // If the task exists, disable.
    {
        IRegisteredTask* pExistingRegisteredTask = NULL;
        hr = pTaskFolder->GetTask(_bstr_t(wstrTaskName.c_str()), &pExistingRegisteredTask);
        if (SUCCEEDED(hr))
        {
            // Task exists, get its value.
            VARIANT_BOOL is_enabled;
            hr = pExistingRegisteredTask->get_Enabled(&is_enabled);
            //判断已存在的任务计划命令的exe文件路径是否为当前exe的路径
            BSTR xml_buff{};
            pExistingRegisteredTask->get_Xml(&xml_buff);
            CSimpleXML xml;
            xml.LoadXMLContentDirect(xml_buff);
            std::wstring command_path = xml.GetNode(L"Command", L"Exec");
            if (path != nullptr)
                *path = command_path;
            WCHAR wszExecutablePath[MAX_PATH];
            GetModuleFileName(NULL, wszExecutablePath, MAX_PATH);
            command_path_match = (command_path == wszExecutablePath);

            pExistingRegisteredTask->Release();
            if (SUCCEEDED(hr))
            {
                // Got the value. Return it.
                hr = (is_enabled == VARIANT_TRUE) ? S_OK : E_FAIL; // Fake success or fail to return the value.
                ExitFunction();
            }
        }
    }

LExit:
    if (pService)
        pService->Release();
    if (pTaskFolder)
        pTaskFolder->Release();
    //delete[] buff;

    return (SUCCEEDED(hr) && command_path_match);
}
