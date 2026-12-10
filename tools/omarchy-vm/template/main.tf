# omarchy-vm workspace: one throwaway or pooled EC2 machine with nested virtualization that runs one Omarchy
# VM (tools/omarchy-vm/host/omvm-host does that part). A spot or gate machine is terminated by a
# stop or a delete. An on-demand test machine is only stopped by a stop (it keeps its disk for the
# pool) and terminated by a delete. Pushed by `omarchy-vm server up` and
# `omarchy-vm template push`, with region and stack from the server's CloudFormation stack.
terraform {
  required_version = ">= 1.9.0"
  required_providers {
    aws = {
      source  = "hashicorp/aws"
      version = "6.73.0"
    }
    coder = {
      source  = "coder/coder"
      version = "2.20.0"
    }
  }
}

variable "region" {
  description = "AWS region of the server and its workspaces."
  type        = string
}

variable "stack" {
  description = "The server's CloudFormation stack name. Every machine is tagged TapestryOmarchyVm=<stack>, the tag the server's IAM role is limited to."
  type        = string
}

variable "max_running" {
  description = "How many workspace machines may run at once in this account and region."
  type        = number
  default     = 8
}

variable "max_hours" {
  description = "Each test machine powers itself off this many hours after it boots (a persistent on-demand machine is then stopped, any other is terminated)."
  type        = number
  default     = 4
}

variable "gate_max_hours" {
  description = "The same limit for a gate machine (purpose gate), which stays up between merge gates so its docker image and compile cache stay warm."
  type        = number
  default     = 168
}

variable "subnet_id" {
  description = "Optional subnet. Empty: a default-VPC subnet in a zone that offers the instance type."
  type        = string
  default     = ""
}

variable "extra_tags" {
  description = "More tags for every machine, volume and security group (for example a cost-allocation tag). Tags are applied at launch only."
  type        = map(string)
  default     = {}
}

provider "aws" {
  region = var.region
}

data "coder_workspace" "me" {}
data "coder_workspace_owner" "me" {}

data "coder_parameter" "instance_type" {
  name         = "instance_type"
  display_name = "Instance type"
  description  = "Intel 7th generation: the only small types with nested virtualization."
  type         = "string"
  default      = "c7i-flex.xlarge"
  mutable      = false
  option {
    name  = "c7i-flex.xlarge (4 vCPU / 8 GiB)"
    value = "c7i-flex.xlarge"
  }
  option {
    name  = "c7i.xlarge (4 vCPU / 8 GiB; when flex has no capacity)"
    value = "c7i.xlarge"
  }
}

data "coder_parameter" "market" {
  name         = "market"
  display_name = "Pricing"
  description  = "Spot costs about a third as much and can be interrupted; on-demand cannot."
  type         = "string"
  default      = "spot"
  mutable      = false
  option {
    name  = "Spot"
    value = "spot"
  }
  option {
    name  = "On-demand"
    value = "on-demand"
  }
}

data "coder_parameter" "purpose" {
  name         = "purpose"
  display_name = "Purpose"
  description  = "test: runs an Omarchy VM and is gone in hours. gate: Docker for `omarchy-vm gate`, kept up for days so its caches stay warm."
  type         = "string"
  default      = "test"
  mutable      = false
  option {
    name  = "Test an Omarchy VM"
    value = "test"
  }
  option {
    name  = "Merge gate (Docker)"
    value = "gate"
  }
}

locals {
  starting      = data.coder_workspace.me.transition == "start"
  is_preview    = data.coder_workspace_owner.me.login_type == null || data.coder_workspace_owner.me.login_type == ""
  instance_type = data.coder_parameter.instance_type.value
  gate          = data.coder_parameter.purpose.value == "gate"
  max_hours     = local.gate ? var.gate_max_hours : var.max_hours
  # An on-demand test machine outlives a Coder stop: stopping the workspace stops the instance
  # and keeps its disk (the Omarchy image, the build cache), so `omarchy-vm down` can park it in
  # the pool and a later `up` can start it again. Spot machines are one-time and can't be stopped;
  # gate machines keep their own lifecycle.
  persistent = !local.gate && data.coder_parameter.market.value == "on-demand"
  # A test machine boots the newest image `omarchy-vm image bake` made for this stack (Ubuntu with
  # QEMU and the rest installed, an Omarchy image fetched and the build cache warm), or stock
  # Ubuntu when there is none. A gate machine always boots stock Ubuntu: it needs Docker, not QEMU.
  ami = !local.gate && length(data.aws_ami_ids.baked.ids) > 0 ? data.aws_ami_ids.baked.ids[0] : data.aws_ssm_parameter.ubuntu.insecure_value
  tags = merge(var.extra_tags, {
    TapestryOmarchyVm = var.stack
    OmarchyVmRole     = "workspace"
    CoderWorkspaceId  = data.coder_workspace.me.id
    CoderWorkspace    = data.coder_workspace.me.name
  })
  subnet_id = var.subnet_id != "" ? var.subnet_id : (length(data.aws_subnets.default.ids) > 0 ? sort(data.aws_subnets.default.ids)[0] : "")
  cloud_config = {
    # A gate machine's coder user runs docker, so the group must exist before the user and the agent do.
    # A machine booted from a baked image carries the ready mark of the machine it was baked from.
    # It is cleared while this instance's setup hasn't run yet: config_scripts_user is cloud-init's
    # mark that the module running runcmd (setup.sh) has run on this instance, missing only on the
    # first boot of an instance, so omvm-host then waits for this machine's own setup. Every
    # instance that has run its setup keeps its mark, the machine baked from and machines launched
    # before this line existed included (a once-per-instance command would run on those the first
    # time they read the new user data, and their setup never runs again). bootcmd runs in
    # cloud-init's network stage, before network-online.target, which the agent unit waits for.
    bootcmd = concat(
      [["cloud-init-per", "once", "coder-gid", "groupadd", "--gid", "2000", "coder"]],
      [["sh", "-c", "test -e /var/lib/cloud/instance/sem/config_scripts_user || rm -f /var/lib/omarchy-vm/ready"]],
      local.gate ? [["cloud-init-per", "once", "docker-gid", "groupadd", "--system", "docker"]] : []
    )
    users = [{ name = "coder", uid = 2000, primary_group = "coder", groups = local.gate ? ["kvm", "docker"] : ["kvm"], shell = "/bin/bash", sudo = null }]
    write_files = [
      { path = "/etc/omarchy-vm/purpose", owner = "root:root", permissions = "0644", content = "${data.coder_parameter.purpose.value}\n" },
      { path = "/etc/omarchy-vm/agent-init", owner = "root:root", permissions = "0755", content = coder_agent.main.init_script },
      { path = "/usr/local/sbin/omarchy-vm-agent", owner = "root:root", permissions = "0755", content = file("${path.module}/agent-start") },
      { path = "/etc/systemd/system/omarchy-vm-agent.service", owner = "root:root", permissions = "0644", content = file("${path.module}/agent.service") },
      { path = "/etc/systemd/system/omarchy-vm-hard-stop.service", owner = "root:root", permissions = "0644", content = file("${path.module}/hard-stop.service") },
      { path = "/etc/systemd/system/omarchy-vm-hard-stop.timer", owner = "root:root", permissions = "0644", content = replace(file("${path.module}/hard-stop.timer"), "@HOURS@", tostring(local.max_hours)) },
      { path = "/usr/local/sbin/omarchy-vm-setup", owner = "root:root", permissions = "0755", content = file("${path.module}/setup.sh") },
    ]
    runcmd = [["/usr/local/sbin/omarchy-vm-setup"]]
  }
}

data "aws_ssm_parameter" "ubuntu" {
  name = "/aws/service/canonical/ubuntu/server/24.04/stable/current/amd64/hvm/ebs-gp3/ami-id"
}

# The images `omarchy-vm image bake` made for this stack, newest first; only available ones (a bake
# in progress has a pending image that can't be launched yet).
data "aws_ami_ids" "baked" {
  owners = ["self"]
  filter {
    name   = "tag:TapestryOmarchyVm"
    values = [var.stack]
  }
  filter {
    name   = "tag:OmarchyVmRole"
    values = ["base"]
  }
  filter {
    name   = "state"
    values = ["available"]
  }
}

data "aws_vpc" "default" {
  count   = var.subnet_id == "" ? 1 : 0
  default = true
}

data "aws_ec2_instance_type_offerings" "zones" {
  location_type = "availability-zone"
  filter {
    name   = "instance-type"
    values = [local.instance_type]
  }
}

data "aws_subnets" "default" {
  filter {
    name   = "vpc-id"
    values = var.subnet_id == "" ? [data.aws_vpc.default[0].id] : ["none"]
  }
  filter {
    name   = "default-for-az"
    values = ["true"]
  }
  filter {
    name   = "availability-zone"
    values = data.aws_ec2_instance_type_offerings.zones.locations
  }
}

data "aws_subnet" "chosen" {
  count = local.subnet_id != "" ? 1 : 0
  id    = local.subnet_id
}

data "aws_instances" "running" {
  instance_state_names = ["pending", "running"]
  filter {
    name   = "tag:TapestryOmarchyVm"
    values = [var.stack]
  }
  filter {
    name   = "tag:OmarchyVmRole"
    values = ["workspace"]
  }
}

resource "coder_agent" "main" {
  arch               = "amd64"
  os                 = "linux"
  auth               = "aws-instance-identity"
  dir                = "/home/coder"
  connection_timeout = 900
}

resource "aws_security_group" "vm" {
  count       = local.persistent ? 1 : data.coder_workspace.me.start_count
  name_prefix = "omarchy-vm-"
  description = "omarchy-vm workspace: no inbound ports; Coder agent and downloads only"
  vpc_id      = data.aws_subnet.chosen[0].vpc_id
  egress {
    description = "Coder tunnel, Omarchy images, GitHub, package mirrors"
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = ["0.0.0.0/0"]
  }
  tags = merge(local.tags, { Name = "omarchy-vm-${data.coder_workspace.me.name}" })

  lifecycle {
    ignore_changes = [tags]
  }
}

resource "aws_instance" "vm" {
  count                       = local.persistent ? 1 : data.coder_workspace.me.start_count
  ami                         = local.ami
  instance_type               = local.instance_type
  subnet_id                   = local.subnet_id
  vpc_security_group_ids      = [aws_security_group.vm[0].id]
  associate_public_ip_address = true
  # Persistent: powering off (the lifetime timer) stops the machine, which stays in the pool.
  # Spot: a one-time spot machine is terminated when it powers off, and AWS refuses this setting.
  instance_initiated_shutdown_behavior = local.persistent ? "stop" : (data.coder_parameter.market.value == "spot" ? null : "terminate")
  user_data_base64                     = base64gzip("#cloud-config\n${yamlencode(local.cloud_config)}")

  cpu_options {
    nested_virtualization = "enabled"
  }
  metadata_options {
    http_endpoint               = "enabled"
    http_tokens                 = "required"
    http_put_response_hop_limit = 1
  }
  root_block_device {
    volume_type           = "gp3"
    volume_size           = 40
    encrypted             = true
    delete_on_termination = true
  }
  dynamic "instance_market_options" {
    for_each = data.coder_parameter.market.value == "spot" ? [1] : []
    content {
      market_type = "spot"
      spot_options {
        spot_instance_type             = "one-time"
        instance_interruption_behavior = "terminate"
      }
    }
  }
  volume_tags = local.tags
  tags        = merge(local.tags, { Name = "omarchy-vm-${data.coder_workspace.me.name}" })

  lifecycle {
    # ami: a newer Ubuntu image or a new bake must not replace a parked machine.
    # associate_public_ip_address, subnet_id: both force replacement, and a stopped instance reads
    # back without its auto-assigned public address; the subnet choice can change when AWS adds a
    # zone. Neither may terminate a parked machine.
    # tags, volume_tags: set at launch only, because the server role may tag only at launch (its
    # CreateTags is limited to ec2:CreateAction RunInstances) and a pool rename changes the
    # workspace name.
    # user_data_base64 is NOT ignored: each workspace build carries the current agent init script
    # (the access URL can change while a machine is parked). When it changes, the provider applies
    # it in place by stopping and starting the instance, and only then; the agent unit reads it
    # from the instance metadata on every start (template/agent-start). A single start build over
    # a running spot workspace with changed user data would try to stop a one-time spot instance
    # and fail; the CLI never does that (it only starts stopped persistent machines).
    ignore_changes = [ami, associate_public_ip_address, subnet_id, tags, volume_tags]
    precondition {
      condition     = local.subnet_id != ""
      error_message = "No default-VPC subnet is in a zone that offers ${local.instance_type}; set the template's subnet_id."
    }
    precondition {
      condition     = local.is_preview || !local.starting || length(data.aws_instances.running.ids) < var.max_running
      error_message = "omarchy-vm: ${var.max_running} workspace machines are already running in ${var.region}. Run `omarchy-vm list` and `omarchy-vm down <name>` for ones you are done with."
    }
  }
}

# A persistent machine's power follows the workspace: running while it is started, stopped while
# it is stopped. (A counted instance is created and destroyed instead.)
resource "aws_ec2_instance_state" "vm" {
  count       = local.persistent ? 1 : 0
  instance_id = aws_instance.vm[0].id
  state       = local.starting ? "running" : "stopped"

  # The provider applies a user-data change by stopping, modifying and STARTING the instance, even
  # one that was stopped. Re-creating this resource after such a change makes it read the real
  # power state again and drive it to the one the build wants.
  lifecycle {
    replace_triggered_by = [aws_instance.vm[0].user_data_base64]
  }
}

# Kept while a persistent machine is stopped: pool code picks a stopped machine by these.
resource "coder_metadata" "vm" {
  count       = local.persistent ? 1 : data.coder_workspace.me.start_count
  resource_id = aws_instance.vm[0].id
  item {
    key   = "instance"
    value = "${aws_instance.vm[0].id} (${local.instance_type}, ${data.coder_parameter.market.value})"
  }
  item {
    key   = "instance_type"
    value = local.instance_type
  }
  item {
    key   = "zone"
    value = aws_instance.vm[0].availability_zone
  }
  item {
    key   = "purpose"
    value = data.coder_parameter.purpose.value
  }
  item {
    key   = "market"
    value = data.coder_parameter.market.value
  }
}
